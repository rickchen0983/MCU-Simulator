// Keil µVision 除錯驅動 (AGDI):把 µVision 的要求轉給模擬器視窗。
// µVision 是 32 位元程式,因此本檔編成 32 位元 DLL;模擬器在另一個行程,以具名管道溝通。
#include "agdi.h"
#include "protocol.h"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
using namespace agdi;
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;

namespace {
HINSTANCE self;
Callback callback; HWND mainWnd; UINT userMsg; Breakpoint** bpHead; u32* curPc;
std::string device, app;
std::atomic<bool> running{false}, stopReq{false};
bool debugged = false, regView = false, hasFpu = false, flashed = false;

// ---------------------------------------------------------------- 記錄與訊息
std::wstring wide(const std::string& s) { std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size())); return w; }
std::string narrow(const std::wstring& w, UINT cp) { std::string s(size_t(WideCharToMultiByte(cp, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0); WideCharToMultiByte(cp, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr); return s; }
std::string ansi(const std::string& s) { return narrow(wide(s), CP_ACP); }
std::string utf8(const char* a) { std::wstring w(size_t(MultiByteToWideChar(CP_ACP, 0, a, -1, nullptr, 0)), 0); MultiByteToWideChar(CP_ACP, 0, a, -1, w.data(), int(w.size())); if (!w.empty()) w.pop_back(); return narrow(w, CP_UTF8); }

/// 記錄檔 %TEMP%\mcusim_keil.log:每次載入驅動時重新開始,超過 1 MB 後停止
void logf(const char* f, ...) {
    static std::mutex m; static FILE* out = nullptr; static long size = 0;
    std::lock_guard l(m);
    if (!out) { wchar_t d[MAX_PATH]; GetTempPathW(MAX_PATH, d); out = _wfsopen((std::wstring(d) + L"mcusim_keil.log").c_str(), L"w", _SH_DENYWR); if (!out) return; }
    if (size > 1'000'000) return;
    va_list a; va_start(a, f); char b[1024]; vsnprintf(b, sizeof b, f, a); va_end(a);
    size += fprintf(out, "%7lu %5lu %s\n", GetTickCount() % 10000000, GetCurrentThreadId(), b); fflush(out);
}
/// 顯示在 µVision 的 Command 視窗
void say(const std::string& s) {
    logf("say: %s", s.c_str());
    if (!mainWnd || !userMsg) return;
    std::string t = ansi(s) + "\r\n"; DWORD_PTR r;
    SendMessageTimeoutA(mainWnd, userMsg, MsgCommandLine, LPARAM(t.c_str()), SMTO_NORMAL, 2000, &r);
}
void complain(const std::string& s) { logf("error: %s", s.c_str()); MessageBoxW(mainWnd, wide(s).c_str(), L"MCU 模擬器", MB_ICONERROR | MB_OK); }

// ---------------------------------------------------------------- 與模擬器連線
struct Link {
    std::mutex m; HANDLE pipe = INVALID_HANDLE_VALUE; std::string error; bool up = false;
    bool transfer(void* p, DWORD n, bool wr) {
        for (u8* b = static_cast<u8*>(p); n;) { DWORD k = 0; if (!(wr ? WriteFile(pipe, b, n, &k, nullptr) : ReadFile(pipe, b, n, &k, nullptr)) || !k) return false; b += k; n -= k; }
        return true;
    }
    bool call(keil::Cmd c, u32 a = 0, u32 b = 0, const void* d = nullptr, u32 n = 0, std::vector<u8>* out = nullptr) {
        std::lock_guard l(m);
        error = "與模擬器的連線已中斷";
        if (pipe == INVALID_HANDLE_VALUE) return false;
        keil::Request q{keil::Magic, c, a, b, n}; keil::Reply r{};
        std::vector<u8> msg(sizeof q + n); std::memcpy(msg.data(), &q, sizeof q); if (n) std::memcpy(&msg[sizeof q], d, n);
        std::vector<u8> body;
        if (!transfer(msg.data(), DWORD(msg.size()), true) || !transfer(&r, sizeof r, false) || r.len > keil::MaxData + 65536) { drop(); return false; }
        body.resize(r.len);
        if (r.len && !transfer(body.data(), r.len, false)) { drop(); return false; }
        if (r.error) { error.assign(body.begin(), body.end()); return false; }
        if (out) *out = std::move(body);
        return true;
    }
    void drop() { if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe); pipe = INVALID_HANDLE_VALUE; up = false; }
    bool open() {
        drop();
        const std::wstring name = L"\\\\.\\pipe\\" + wide(keil::PipeName);
        bool started = false;
        for (const ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 20000; Sleep(100)) {
            pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
            if (pipe != INVALID_HANDLE_VALUE) return true;
            if (GetLastError() == ERROR_PIPE_BUSY) { WaitNamedPipeW(name.c_str(), 1000); continue; }
            if (!started && !(started = launch())) return false;
        }
        error = "模擬器沒有回應";
        return false;
    }
    bool launch() {                                                  // 優先使用 Qt Creator 建置的 build\qt,否則用與本 DLL 同資料夾的版本
        wchar_t path[MAX_PATH]; GetModuleFileNameW(self, path, MAX_PATH);
        std::wstring dir = path; dir.resize(dir.find_last_of(L'\\') + 1);
        if (GetFileAttributesW((dir + L"..\\qt\\mcusim-gui.exe").c_str()) != INVALID_FILE_ATTRIBUTES) dir += L"..\\qt\\";
        std::wstring exe = dir + L"mcusim-gui.exe", cmd = L"\"" + exe + L"\" --keil";
        STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) { error = "無法啟動模擬器 " + narrow(exe, CP_UTF8); return false; }
        AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        logf("started simulator");
        return true;
    }
} sim;

bool connect() {
    std::vector<u8> name;
    bool ok = false;
    for (int i = 0; i < 10 && !ok; i++) {                            // 上一個連線可能還沒完全關閉
        if (i) Sleep(200);
        if (!sim.open()) break;
        ok = sim.call(keil::Hello, keil::Version, 0, device.data(), u32(device.size()), &name);
        if (!ok && sim.pipe != INVALID_HANDLE_VALUE) break;          // 模擬器回覆了錯誤
    }
    if (!ok) { complain("無法連線到 MCU 模擬器。\n\n" + sim.error); sim.drop(); return false; }
    sim.up = true; debugged = flashed = regView = false;
    say("已連線到 MCU 模擬器:" + std::string(name.begin(), name.end()));
    return true;
}
bool regs(keil::Regs& r) {
    std::vector<u8> b;
    if (!sim.call(keil::GetRegs, 0, 0, nullptr, 0, &b) || b.size() != sizeof r) return false;
    std::memcpy(&r, b.data(), sizeof r); hasFpu = r.hasFpu;
    return true;
}
struct State : keil::Status { std::string text; };
bool unpack(const std::vector<u8>& b, State& s) {
    if (b.size() < sizeof(keil::Status)) return false;
    std::memcpy(static_cast<keil::Status*>(&s), b.data(), sizeof(keil::Status)); s.text.assign(b.begin() + sizeof(keil::Status), b.end());
    return true;
}
bool state(State& s) { std::vector<u8> b; return sim.call(keil::GetStatus, 0, 0, nullptr, 0, &b) && unpack(b, s); }
extern bool stale;
void publish(u32 pc) { stale = true; if (curPc) *curPc = pc; }

// ---------------------------------------------------------------- 記憶體屬性:µVision 直接讀取這些陣列
std::mutex attrLock; std::unordered_map<u32, std::unique_ptr<u32[]>> attrs;
u32* attr(u32 a) {
    std::lock_guard l(attrLock);
    auto& seg = attrs[a >> 16];
    if (!seg) { seg = std::make_unique<u32[]>(0x4000); std::fill_n(seg.get(), 0x4000, u32(AtExec | AtRead | AtWrite)); }
    return &seg[a >> 2 & 0x3FFF];
}
constexpr u32 BpBits = AtBreak | AtBpDisabled;
void mark(u32 a, u32 bits) { const int sh = a & 2 ? 16 : 0; u32* p = attr(a); *p = (*p & ~(BpBits << sh)) | bits << sh; }
u32 marks(u32 a) { return *attr(a) >> (a & 2 ? 16 : 0) & BpBits; }
void clearMarks() { std::lock_guard l(attrLock); for (auto& [k, s] : attrs) for (int i = 0; i < 0x4000; i++) s[size_t(i)] &= ~(BpBits | BpBits << 16 | AtWatch); }

// ---------------------------------------------------------------- 執行
std::vector<keil::BreakSpec> breakSpecs() {
    std::vector<keil::BreakSpec> v;
    for (Breakpoint* b = bpHead ? *bpHead : nullptr; b; b = b->next) {
        if (!b->enabled) continue;
        if (b->type == AddressBreak) v.push_back({b->adr & ~1u, 0, 0});
        else if (b->type == AccessBreak) v.push_back({b->adr, max(1u, b->objects ? b->many * max(1u, b->tsize) : b->many), b->acc & 3u});
    }
    return v;
}
/// 停下後依 µVision 的中斷點表決定是否真的要停(次數、條件、附帶命令)
bool shouldStop(const State& s, u32 temp) {
    if (stopReq || (s.why != keil::Break && s.why != keil::Watch)) return true;
    if (s.why == keil::Break && s.pc == (temp & ~1u)) return true;
    bool stop = false;                                               // 清單中找不到 = 停下的瞬間剛好被移除,繼續執行
    for (Breakpoint* b = bpHead ? *bpHead : nullptr; b; b = b->next) {
        if (!b->enabled) continue;
        if (s.why == keil::Break ? b->type != AddressBreak || (b->adr & ~1u) != s.pc : b->type != AccessBreak || b->adr != s.watch) continue;
        if (b->type == AccessBreak && b->recalc && b->expr && callback) { running = false; const bool t = callback(CbTrueExpr, b->expr); running = true; if (!t) continue; }
        if (b->rcount > 1) { b->rcount--; continue; }
        if (b->cmd && *b->cmd && callback) { running = false; callback(CbExecCmd, b->cmd); running = true; continue; }
        stop = true;
    }
    return stop;
}
u32 run(u32 temp, Addr* pos) {                                       // 在 µVision 的執行緒中等到停止
    static bool warned = false;
    for (Breakpoint* b = bpHead ? *bpHead : nullptr; b && !warned; b = b->next)
        if (b->enabled && b->type == ConditionalBreak) { warned = true; say("*** MCU 模擬器不支援條件中斷點(每道指令都要計算的運算式),已略過。可改用存取中斷點 (BS WRITE ...)。"); }
    State s{};
    for (;;) {
        const auto list = breakSpecs();
        if (!sim.call(keil::Go, temp, 0, list.data(), u32(list.size() * sizeof(keil::BreakSpec)))) { say("*** " + sim.error); return NoTarget; }
        bool sent = false;
        for (;;) {
            if (stopReq && !sent) { sim.call(keil::Halt); sent = true; }
            if (!state(s)) { say("*** " + sim.error); return NoTarget; }
            if (!s.running) break;
            Sleep(5);
        }
        if (shouldStop(s, temp)) break;
    }
    if (pos) { pos->adr = s.pc; pos->err = 0; }
    publish(s.pc);
    if (s.why >= keil::Fault && s.why < keil::Paused && !s.text.empty()) say("*** 模擬器停止:" + s.text);
    logf("stopped pc=%08X why=%u", s.pc, s.why);
    return Ok;
}

// ---------------------------------------------------------------- 燒錄
struct Busy {
    Progress p{}; std::string label;
    Busy(const char* t) : label(ansi(t)) { p = {1, 0, 0, 100, label.c_str(), nullptr}; if (callback) callback(CbProgress, &p); }
    void set(int v) { p.job = 3; p.pos = v; if (callback) callback(CbProgress, &p); }
    ~Busy() { p.job = 2; if (callback) callback(CbProgress, &p); }
};
u32 download() {
    if (!callback) return WriteFailed;
    Busy busy("載入到模擬器…");
    u64 done = 0;
    struct Chunk { u32 a; std::vector<u8> d; }; std::vector<Chunk> all;
    for (auto* f = reinterpret_cast<FlashBlock*>(callback(CbGetFlashParam, nullptr)); f && f->many; f = reinterpret_cast<FlashBlock*>(callback(CbGetFlashParam, f))) {
        if (f->stop) return WriteFailed;
        all.push_back({f->start, {f->image, f->image + f->many}}); done += f->many;
        logf("flash %08X + %X", f->start, f->many);
    }
    if (all.empty()) { complain("沒有可載入的程式,請先在 Keil 建置專案。"); return WriteFailed; }
    for (int pass = 0; pass < 2; pass++)                             // 先抹除全部再寫入,相鄰區塊才不會互相抹掉
        for (const auto& c : all)
            for (size_t o = 0; o < c.d.size(); o += keil::MaxData / 2) {
                const u32 n = u32(min(c.d.size() - o, size_t(keil::MaxData / 2)));
                if (!sim.call(keil::Program, c.a + u32(o), pass == 0, &c.d[o], n)) { complain("載入失敗:" + sim.error); return WriteFailed; }
            }
    busy.set(100);
    flashed = true;
    say("已載入 " + std::to_string(done) + " bytes 到模擬器");
    return Ok;
}

// ---------------------------------------------------------------- Registers 視窗
RegGroup groups[] = {{0, 1, "Core"}, {0, 0, "Banked"}, {0, 0, "System"}, {0, 1, "Simulator"}, {0, 0, "FPU"}};
std::vector<RegItem> items; keil::Regs shown; bool stale = true;   // stale:模擬器狀態可能已改變
enum Id : u16 { IdMsp = 0x11, IdPsp, IdBasepri = 0x20, IdPrimask, IdFaultmask, IdControl, IdMode = 0x30, IdStack, IdCycles, IdTime, IdS0 = 0x90, IdFpscr = 0xB0, IdXpsr = 0x100 };
void addReg(u16 g, u16 id, const char* name, bool canChange = true) { RegItem r{}; r.desc = 1; r.group = g; r.item = id; strncpy_s(r.name, name, _TRUNCATE); r.isPc = id == 15; r.canChange = canChange; items.push_back(r); }
void regGet(RegItem* it, int n) {
    const u32 mode = u32(n) & 0xF0000000;                            // 通知「即將更新」時 it 可能為空
    if (mode == 0x80000000) stale = true;
    if (mode || !it) return;
    if (stale && !running && regs(shown)) stale = false;
    const auto& r = shown; u64 v = 0; const u16 id = it->item;
    const char* fmt = "0x%08X"; char text[32] = "";
    if (id < 16) v = r.r[id];
    else if (id >= IdS0 && id < IdS0 + 32) { v = r.s[id - IdS0]; float f; const u32 w = u32(v); std::memcpy(&f, &w, 4); snprintf(text, sizeof text, "%.7g", double(f)); }
    else switch (id) {
    case IdXpsr: v = r.xpsr; break;
    case IdXpsr + 1: v = r.xpsr >> 31; fmt = "%u"; break;
    case IdXpsr + 2: v = r.xpsr >> 30 & 1; fmt = "%u"; break;
    case IdXpsr + 3: v = r.xpsr >> 29 & 1; fmt = "%u"; break;
    case IdXpsr + 4: v = r.xpsr >> 28 & 1; fmt = "%u"; break;
    case IdXpsr + 5: v = r.xpsr >> 24 & 1; fmt = "%u"; break;
    case IdXpsr + 6: v = r.xpsr & 511; fmt = "%u"; break;
    case IdMsp: v = r.msp; break; case IdPsp: v = r.psp; break;
    case IdBasepri: v = r.basepri; fmt = "0x%02X"; break; case IdPrimask: v = r.primask; fmt = "%u"; break;
    case IdFaultmask: v = r.faultmask; fmt = "%u"; break; case IdControl: v = r.control; fmt = "0x%02X"; break;
    case IdMode: v = r.xpsr & 511; snprintf(text, sizeof text, v ? "Handler" : "Thread"); break;
    case IdStack: v = r.control >> 1 & 1; snprintf(text, sizeof text, v ? "PSP" : "MSP"); break;
    case IdCycles: v = r.cycles; snprintf(text, sizeof text, "%llu", v); break;
    case IdTime: v = r.ps; snprintf(text, sizeof text, "%.9f s", double(v) / 1e12); break;
    case IdFpscr: v = r.fpscr; break;
    }
    if (!text[0]) snprintf(text, sizeof text, fmt, u32(v));
    const u8 hi = it->v.u64 != v; if (hi || it->highlight) it->redraw = 1;
    it->highlight = hi; it->v.u64 = v; strcpy_s(it->text, text);
}
int32_t regSet(RegItem* it, Value* v) {
    if (!it || !v || running) return 0;
    const u16 id = it->item; u32 n;
    if (id < 16) n = id;
    else if (id >= IdS0 && id < IdS0 + 32) n = id - IdS0 + 32;
    else switch (id) { case IdXpsr: n = 16; break; case IdMsp: n = 17; break; case IdPsp: n = 18; break; case IdControl: n = 20; break; case IdPrimask: n = 21; break; case IdBasepri: n = 22; break; case IdFaultmask: n = 23; break; case IdFpscr: n = 64; break; default: return 0; }
    if (!sim.call(keil::SetReg, n, v->u32)) return 0;
    stale = true; if (n == 15) publish(v->u32 & ~1u);
    return 1;
}
void installRegView() {
    if (regView || !callback) return;
    keil::Regs r; if (!regs(r)) return;
    shown = r; items.clear();
    char n[16];
    for (u16 i = 0; i < 16; i++) { if (i < 13) snprintf(n, sizeof n, "R%u", i); else strcpy_s(n, i == 13 ? "R13 (SP)" : i == 14 ? "R14 (LR)" : "R15 (PC)"); addReg(0, i, n); }
    addReg(0, IdXpsr, "xPSR");
    for (u16 i = 1; i <= 6; i++) { static const char* f[] = {"N", "Z", "C", "V", "T", "ISR"}; addReg(0, u16(IdXpsr + i), f[i - 1], false); }
    addReg(1, IdMsp, "MSP"); addReg(1, IdPsp, "PSP");
    if (hasFpu) addReg(2, IdBasepri, "BASEPRI");
    addReg(2, IdPrimask, "PRIMASK"); if (hasFpu) addReg(2, IdFaultmask, "FAULTMASK"); addReg(2, IdControl, "CONTROL");
    addReg(3, IdMode, "Mode", false); addReg(3, IdStack, "Stack", false); addReg(3, IdCycles, "Cycles", false); addReg(3, IdTime, "Time", false);
    if (hasFpu) { for (u16 i = 0; i < 32; i++) { snprintf(n, sizeof n, "S%u", i); addReg(4, u16(IdS0 + i), n, false); } addReg(4, IdFpscr, "FPSCR"); }
    RegView v{hasFpu ? 5 : 4, int32_t(items.size()), groups, items.data(), regGet, regSet};
    callback(CbInitRegView, &v);
    regView = true;
}

void takeBlock(const void* p) {
    if (!p) return;
    const auto* d = static_cast<const DebugBlock*>(p);
    device.assign(d->device, strnlen(d->device, sizeof d->device));
    logf("device '%s' app '%.259s' driver '%.259s'", device.c_str(), d->app, d->targDll);
}
void resetTarget() {
    sim.call(keil::Reset); installRegView();
    keil::Regs r; if (regs(r)) { publish(r.r[15]); logf("reset pc=%08X", r.r[15]); }
}
void disconnect() {
    if (sim.up) sim.call(keil::Bye, flashed && !debugged);
    sim.drop(); running = stopReq = false; regView = false; bpHead = nullptr;
    clearMarks();
}
void about(HWND) {
    wchar_t path[MAX_PATH]; GetModuleFileNameW(self, path, MAX_PATH);
    MessageBoxW(mainWnd ? mainWnd : GetActiveWindow(), (std::wstring(L"不需要設定。\n\n按下 Start Debug Session 時會自動開啟模擬器視窗,並依專案的晶片選擇開發板:\n"
        L"  STM32F030 → NUCLEO-F030R8\n  STM32L476 → STM32L476G-DISCO\n  STM32F746 → STM32F746G-DISCO\n\n驅動程式:") + path).c_str(), L"MCU 模擬器", MB_ICONINFORMATION);
}
}

BOOL APIENTRY DllMain(HINSTANCE h, DWORD why, void*) { if (why == DLL_PROCESS_ATTACH) self = h; return TRUE; }

// ---------------------------------------------------------------- 匯出函式
AGDI_EXPORT int EnumUvARM7(void* p, DWORD code) { logf("EnumUvARM7 %lu", code); if (code != 2) return 0; takeBlock(p); return 7; }
AGDI_EXPORT int DllUv3Cap(DWORD code, void* p) {
    logf("DllUv3Cap %lu", code);
    switch (code) {
    case 1: case 110: about(nullptr); return 0;
    case 2: return 7;                                                // ARM 系列
    case 100: return 1;                                              // 支援 Flash 下載
    case 109: takeBlock(p); return 0;
    }
    return 0;
}
AGDI_EXPORT u32 AG_Init(u16 code, void* p) {
    const u16 sub = code & 0xFF;
    if ((code & 0xFF00) != ExecItem || sub != 0x12) logf("AG_Init %04X %p", code, p);
    constexpr u32 features = MemAccR | ResetR;
    switch (code & 0xFF00) {
    case InitFeatures: if (p) *static_cast<u32*>(p) = features; return connect() ? 0 : 1;
    case GetFeature: return sub >= 1 && sub <= 7 ? features >> (sub - 1) & 1 : 0;
    case InitItem:
        switch (sub) {
        case MainWindow: mainWnd = static_cast<HWND>(p); break;
        case BpHead: bpHead = static_cast<Breakpoint**>(p); break;
        case CurPc: curPc = static_cast<u32*>(p); break;
        case UserMsg: userMsg = UINT(reinterpret_cast<UINT_PTR>(p)); break;
        case SetCallback: callback = reinterpret_cast<Callback>(p); break;
        case FlashInit: return sim.up ? Ok : NoTarget;
        case FlashStart: { const u32 e = download(); if (!e) sim.call(keil::Reset); return e; }
        case StartLoad: if (p) { app = utf8(static_cast<LoadParams*>(p)->file); logf("load %s", app.c_str()); } break;
        case EndLoad:
            if (!sim.up) break;
            if (!app.empty()) sim.call(keil::Symbols, 0, 0, app.data(), u32(app.size()));
            resetTarget();                                           // 未勾選 Run to main 時 Keil 不會再送重置命令
            break;
        }
        return Ok;
    case ExecItem:
        switch (sub) {
        case Uninit: disconnect(); break;
        case ResetTarget: {
            if (!sim.up) break;
            resetTarget();
            if (callback) { char hook[] = "OnStopAfterReset"; callback(CbExecHook, hook); }
            break;
        }
        case StopRequest: stopReq = true; break;
        }
        return Ok;
    }
    return Ok;
}
AGDI_EXPORT u32 AG_MemAtt(u16 code, u32 bits, Addr* a) {
    if (!a) return Ok;
    switch (code) {
    case MemMap: logf("map %08X + %X attr %X", a->adr, a->len, bits); a->err = 0; return Ok;
    case GetAtt: a->adr = u32(reinterpret_cast<uintptr_t>(attr(a->adr))); return Ok;
    case GetAttSegment: a->adr = u32(reinterpret_cast<uintptr_t>(attr(a->adr & ~0xFFFFu))); return Ok;
    case SetAtt: case ClearCoverage: return Ok;
    }
    return InvalidOp;
}
/// 中斷點清單在 Go 時送出;執行中的變更要另外通知模擬器
void liveBreak(u32 a, bool on) { if (running && sim.up && !sim.call(keil::SetBreak, a, on)) say("*** 無法更新中斷點:" + sim.error); }
AGDI_EXPORT u32 AG_BpInfo(u16 code, void* p) {
    if (code == BpKillAll) { clearMarks(); liveBreak(~0u, false); return 0; }
    if (code == BpDisableAll) { liveBreak(~0u, false); for (Breakpoint* b = bpHead ? *bpHead : nullptr; b; b = b->next) if (b->type == AddressBreak) mark(b->adr & ~1u, AtBpDisabled); return 0; }
    if (!p) return 0;
    const u32 a = static_cast<Addr*>(p)->adr & ~1u;
    if (code != BpQuery && code != BpExQuery) logf("AG_BpInfo %X %08X", code, a);
    switch (code) {
    case BpQuery: case BpExQuery: return marks(a);
    case BpCanHandle: return 1;
    case BpAddrValid: return 0;                                      // 0 = 有效
    case BpSet: case BpEnable: mark(a, AtBreak); liveBreak(a, true); return marks(a);
    case BpDisable: mark(a, AtBpDisabled); liveBreak(a, false); return marks(a);
    case BpKill: mark(a, 0); liveBreak(a, false); return 0;
    }
    return 0;
}
AGDI_EXPORT Breakpoint* AG_BreakFunc(u16 code, u16, Addr*, Breakpoint* b) {
    logf("AG_BreakFunc %X type %d adr %08X on %d", code, b ? int(b->type) : -1, b ? b->adr : 0, b ? int(b->enabled) : -1);
    if (code == BfGetHead) return nullptr;
    if (code == BfClearAttr) clearMarks();
    if (code == BfSetAttr) for (Breakpoint* x = bpHead ? *bpHead : nullptr; x; x = x->next) if (x->type == AddressBreak) mark(x->adr & ~1u, x->enabled ? AtBreak : AtBpDisabled);
    if (b && b->type == AddressBreak) {
        if (code == BfLink || code == BfChange) mark(b->adr & ~1u, b->enabled ? AtBreak : AtBpDisabled);
        else if (code == BfUnlink) mark(b->adr & ~1u, 0);
    }
    return b;
}
AGDI_EXPORT u32 AG_GoStep(u16 code, u32 steps, Addr* a) {
    logf("AG_GoStep %u n=%u adr=%08X", code, steps, a ? a->adr : 0);
    if (code == StopRun) { stopReq = true; return Ok; }
    if (!sim.up) return NoTarget;
    debugged = true; stopReq = false; running = true;
    u32 e = InvalidOp;
    switch (code) {
    case NStep: {
        std::vector<u8> b; State s{};
        if (!sim.call(keil::Step, max(1u, steps), 0, nullptr, 0, &b) || !unpack(b, s)) { running = false; say("*** " + sim.error); return NoTarget; }
        if (a) { a->adr = s.pc; a->err = 0; }
        publish(s.pc);
        running = false;
        if (s.why != keil::Paused && s.why != keil::Break && !s.text.empty()) say("*** 模擬器停止:" + s.text);
        return Ok;
    }
    case GoTilAddr: e = run(a ? a->adr & ~1u : 1, a); break;
    case GoForBreak: e = run(1, a); break;
    case WaitForBreak: e = Ok; break;
    }
    running = false;
    return e;
}
AGDI_EXPORT u32 AG_MemAcc(u16 code, u8* p, Addr* a, u32 n) {
    if (!sim.up) return NoTarget;
    if (code == FlashErase || code == FlashRun) { if (code == FlashRun) sim.call(keil::Reset); return Ok; }
    if (!a || !p) return InvalidOp;
    a->err = 0;
    switch (code) {
    case Read: case ReadOpcode: case FlashVerify: {
        for (u32 o = 0; o < n;) {
            const u32 k = min(n - o, 0x10000u); std::vector<u8> b;
            if (!sim.call(keil::Read, a->adr + o, k, nullptr, 0, &b) || b.size() != k || (code == FlashVerify && std::memcmp(b.data(), p + o, k))) { a->err = a->adr + o; return ReadFailed; }
            if (code != FlashVerify) std::memcpy(p + o, b.data(), k);
            o += k;
        }
        return Ok;
    }
    case Write: case WriteOpcode: case FlashWrite:
        for (u32 o = 0; o < n;) {
            const u32 k = min(n - o, 0x10000u);
            if (!(code == Write ? sim.call(keil::Write, a->adr + o, 0, p + o, k) : sim.call(keil::Program, a->adr + o, 0, p + o, k))) { a->err = a->adr + o; logf("write %u %08X + %X: %s", code, a->adr + o, k, sim.error.c_str()); return WriteFailed; }
            o += k;
        }
        return Ok;
    }
    logf("AG_MemAcc %u not supported", code);
    return InvalidOp;
}
AGDI_EXPORT u32 AG_RegAcc(u16 code, u32 n, Value* v) {
    if (!sim.up) return NoTarget;
    if (!v) return InvalidOp;
    if (running) return NoAccess;
    keil::Regs r; if (!regs(r)) return ReadFailed;
    u32 id, now;
    if (n < 16) { id = n; now = r.r[n]; }
    else if (n >= 0x90 && n < 0xB0) { id = n - 0x90 + 32; now = r.s[n - 0x90]; }
    else switch (n) { case 16: id = 16; now = r.xpsr; break; case 17: id = 17; now = r.msp; break; case 18: id = 18; now = r.psp; break; default: logf("AG_RegAcc %X not supported", n); return InvalidOp; }
    if (code == Read) { v->u64 = now; return Ok; }
    if (code != Write) return InvalidOp;
    if (!sim.call(keil::SetReg, id, v->u32)) return WriteFailed;
    if (id == 15) publish(v->u32 & ~1u);
    return Ok;
}
AGDI_EXPORT u32 AG_AllReg(u16 code, void* p) {
    if (!sim.up) return NoTarget;
    if (!p) return InvalidOp;
    if (running) return NoAccess;
    keil::Regs r; if (!regs(r)) return ReadFailed;
    switch (code) {
    case Read: {
        CoreRegs c{}; std::memcpy(c.r, r.r, sizeof c.r); c.xpsr = r.xpsr; c.msp = r.msp; c.psp = r.psp;
        c.primask = u8(r.primask); c.basepri = u8(r.basepri); c.faultmask = u8(r.faultmask); c.control = u8(r.control); c.cycles = int64_t(r.cycles);
        std::memcpy(p, &c, sizeof c); publish(r.r[15]);
        return Ok;
    }
    case Write: {
        CoreRegs c; std::memcpy(&c, p, sizeof c); bool ok = true;
        auto set = [&](u32 id, u32 now, u32 v) { if (now != v) ok = ok && sim.call(keil::SetReg, id, v); };   // 只寫有改變的,避免 SP 與 MSP/PSP 互相蓋掉
        set(20, r.control, c.control); for (u32 i = 0; i < 15; i++) set(i, r.r[i], c.r[i]);
        set(16, r.xpsr, c.xpsr); set(17, r.msp, c.msp); set(18, r.psp, c.psp); set(21, r.primask, c.primask); set(22, r.basepri, c.basepri); set(23, r.faultmask, c.faultmask);
        set(15, r.r[15], c.r[15] & ~1u); publish(c.r[15] & ~1u);
        return ok ? Ok : WriteFailed;
    }
    case ReadFpu: { FpuRegs f{}; std::memcpy(f.s, r.s, sizeof f.s); f.fpscr = r.fpscr; std::memcpy(p, &f, sizeof f); return Ok; }
    case WriteFpu: { FpuRegs f; std::memcpy(&f, p, sizeof f); bool ok = true; for (u32 i = 0; i < 32; i++) if (f.s[i] != r.s[i]) ok = ok && sim.call(keil::SetReg, 32 + i, f.s[i]); if (f.fpscr != r.fpscr) ok = ok && sim.call(keil::SetReg, 64, f.fpscr); return ok ? Ok : WriteFailed; }
    }
    logf("AG_AllReg %u not supported", code);
    return InvalidOp;
}
AGDI_EXPORT u32 AG_Serial(u16, u32, u32, void*) { return Ok; }
AGDI_EXPORT u32 AG_HistFunc(u32, int32_t, int32_t, void*) { return 0; }
