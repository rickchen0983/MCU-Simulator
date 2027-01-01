// 不需要 Keil 的驅動測試:扮演 µVision,載入 mcusim_keil.dll 並依相同順序呼叫。32 位元程式。
// 用法:keil_test <mcusim_keil.dll> <韌體.elf> <晶片名稱> <會反覆呼叫的函式>
#include "../keil/agdi.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
using namespace agdi;
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t;

static std::vector<u8> elf; static std::vector<FlashBlock> blocks; static size_t nextBlock;
static RegView view; static std::vector<RegItem> viewItems; static int progress, exprResult = 1, exprCalls, commands;
static int failures;
#define CHECK(x, ...) do { const bool ok_ = (x); printf("%s %s", ok_ ? "ok  " : "FAIL", #x); printf("  " __VA_ARGS__); puts(""); failures += !ok_; } while (0)

static u32 symbol(const char* name) {
    u32 so; u16 n; std::memcpy(&so, &elf[32], 4); std::memcpy(&n, &elf[48], 2);
    auto sec = [&](u32 i) { return reinterpret_cast<const u32*>(&elf[so + i * 40]); };
    for (u32 i = 0; i < n; i++) if (sec(i)[1] == 2) for (u32 o = 0; o < sec(i)[5]; o += 16) {
        const u32* s = reinterpret_cast<const u32*>(&elf[sec(i)[4] + o]);
        if (!strcmp(reinterpret_cast<const char*>(&elf[sec(sec(i)[6])[4] + s[0]]), name)) return s[1] & ~1u;
    }
    printf("no symbol %s\n", name); exit(2);
}
static u32 onCallback(u32 code, void* p) {
    switch (code) {
    case CbGetFlashParam: {
        static FlashBlock end; if (!p) nextBlock = 0;
        return u32(nextBlock < blocks.size() ? &blocks[nextBlock++] : &end);
    }
    case CbInitRegView: view = *static_cast<RegView*>(p); break;
    case CbProgress: progress++; break;
    case CbTrueExpr: exprCalls++; return exprResult;
    case CbExecCmd: commands++; break;
    }
    return 0;
}
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) return 2;
    std::ifstream f(argv[2], std::ios::binary); elf.assign(std::istreambuf_iterator<char>(f), {});
    u32 ph; u16 pn; std::memcpy(&ph, &elf[28], 4); std::memcpy(&pn, &elf[44], 2); u32 total = 0;
    for (u16 i = 0; i < pn; i++) { const u32* h = reinterpret_cast<const u32*>(&elf[ph + i * 32]); if (h[0] == 1 && h[4]) { FlashBlock b{}; b.start = h[3]; b.many = h[4]; b.image = &elf[h[1]]; total += h[4]; blocks.push_back(b); } }
    for (auto& b : blocks) b.total = total;

    HMODULE dll = LoadLibraryA(argv[1]); if (!dll) { printf("cannot load %s (%lu)\n", argv[1], GetLastError()); return 2; }
    auto get = [&](const char* n) { FARPROC p = GetProcAddress(dll, n); if (!p) { printf("missing export %s\n", n); exit(2); } return p; };
    auto enumUv = reinterpret_cast<int (*)(void*, DWORD)>(get("EnumUvARM7")); auto cap = reinterpret_cast<int (*)(DWORD, void*)>(get("DllUv3Cap"));
    auto init = reinterpret_cast<u32 (*)(u16, void*)>(get("AG_Init")); auto memAtt = reinterpret_cast<u32 (*)(u16, u32, Addr*)>(get("AG_MemAtt"));
    auto bpInfo = reinterpret_cast<u32 (*)(u16, void*)>(get("AG_BpInfo")); auto breakFunc = reinterpret_cast<Breakpoint* (*)(u16, u16, Addr*, Breakpoint*)>(get("AG_BreakFunc"));
    auto goStep = reinterpret_cast<u32 (*)(u16, u32, Addr*)>(get("AG_GoStep")); auto memAcc = reinterpret_cast<u32 (*)(u16, u8*, Addr*, u32)>(get("AG_MemAcc"));
    auto allReg = reinterpret_cast<u32 (*)(u16, void*)>(get("AG_AllReg")); auto regAcc = reinterpret_cast<u32 (*)(u16, u32, Value*)>(get("AG_RegAcc"));
    get("AG_Serial"); get("AG_HistFunc");

    auto* block = new DebugBlock{}; strcpy_s(block->device, argv[3]);
    CHECK(enumUv(block, 2) == 7); CHECK(cap(2, nullptr) == 7); CHECK(cap(100, nullptr) == 1); cap(109, block);
    static Breakpoint* head = nullptr; static u32 curPc = 0; u32 supp = 0;
    const auto t0 = std::chrono::steady_clock::now();
    init(InitItem | SetCallback, reinterpret_cast<void*>(&onCallback)); init(InitItem | BpHead, &head); init(InitItem | CurPc, &curPc);
    if (const u32 e = init(InitFeatures, &supp)) { printf("FAIL connect %u\n", e); return 1; }
    printf("connected in %lld ms\n", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    CHECK(init(GetFeature | 1, nullptr) == 1); CHECK(init(GetFeature | 3, nullptr) == 0);
    init(InitItem | BpHead, &head);
    CHECK(init(InitItem | FlashInit, nullptr) == 0); CHECK(init(InitItem | FlashStart, nullptr) == 0); CHECK(progress >= 2);
    static LoadParams lp{}; GetFullPathNameA(argv[2], sizeof lp.file, lp.file, nullptr); init(InitItem | StartLoad, &lp); init(InitItem | EndLoad, nullptr);
    init(ExecItem | ResetTarget, nullptr);

    auto pc = [&] { CoreRegs r{}; allReg(Read, &r); return r.r[15]; };
    auto word = [&](u32 a) { u32 v = 0; Addr x{a}; if (memAcc(Read, reinterpret_cast<u8*>(&v), &x, 4)) printf("read failed %08X\n", a); return v; };
    const u32 reset = symbol("Reset_Handler"), mainPc = symbol("main"), func = symbol(argv[4]), ms = symbol("ms");
    CHECK(pc() == reset, "%08X", pc()); CHECK(curPc == reset); CHECK(view.items > 20);
    for (const auto& b : blocks) { Addr a{b.start}; CHECK(memAcc(FlashVerify, b.image, &a, b.many) == 0, "%08X + %X", b.start, b.many); }
    { Addr a{0x10}; u8 x[4]; (void)x; Addr bad{0x90FFFFF0 + 0x20000000}; CHECK(memAcc(Read, x, &bad, 4) == ReadFailed && bad.err == bad.adr); (void)a; }

    Addr to{mainPc}; CHECK(goStep(GoTilAddr, 0, &to) == 0 && to.adr == mainPc, "%08X", to.adr); CHECK(pc() == mainPc && curPc == mainPc);
    { Addr a{}; const u32 before = pc(); goStep(NStep, 1, &a); CHECK(a.adr != before && a.adr == pc(), "%08X", a.adr); }

    Breakpoint bp{}; bp.type = AddressBreak; bp.enabled = 1; bp.adr = func | 1; bp.rcount = bp.ocount = 1; bp.number = 0;
    CHECK(breakFunc(BfAccept, 0, nullptr, &bp) == &bp); head = &bp; breakFunc(BfLink, 0, nullptr, &bp);
    { Addr a{func}; CHECK(bpInfo(BpQuery, &a) == AtBreak); Addr g{func}; memAtt(GetAtt, 0, &g); CHECK(*reinterpret_cast<u32*>(g.adr) >> (func & 2 ? 16 : 0) & AtBreak); }
    Addr any{~0u}; CHECK(goStep(GoForBreak, 0, &any) == 0 && any.adr == func, "%08X", any.adr);
    const u32 ms1 = word(ms); any.adr = ~0u; goStep(GoForBreak, 0, &any); CHECK(any.adr == func, "ms %u -> %u", ms1, word(ms));
    // 單步不會跳進中斷:每步都留在 main 與它呼叫的函式中
    { const u32 systick = symbol("SysTick_Handler"); bool jumped = false; CoreRegs r; for (int i = 0; i < 3000; i++) { Addr a{}; goStep(NStep, 1, &a); jumped |= a.adr == systick; } allReg(Read, &r); CHECK(!jumped && !(r.xpsr & 511), "3000 steps, pc %08X", pc()); }
    { const auto t = std::chrono::steady_clock::now(); for (int i = 0; i < 300; i++) { Addr a{}; goStep(NStep, 1, &a); } printf("step %.3f ms each\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / 300); }
    // 第 3 次才停
    bp.rcount = 3; any.adr = ~0u; goStep(GoForBreak, 0, &any); CHECK(any.adr == func && bp.rcount == 1);
    // 附帶命令的中斷點:執行命令後繼續,直到按下停止
    { char cmd[] = "printf(\"x\")"; bp.cmd = cmd; std::thread stop([&] { Sleep(1500); goStep(StopRun, 0, nullptr); }); any.adr = ~0u; CHECK(goStep(GoForBreak, 0, &any) == 0); stop.join(); CHECK(commands > 0, "%d commands", commands); bp.cmd = nullptr; }
    bp.enabled = 0; breakFunc(BfChange, 0, nullptr, &bp); { Addr a{func}; CHECK(bpInfo(BpQuery, &a) == AtBpDisabled); }

    // 監看點:ms 變數的寫入
    Breakpoint wp{}; wp.type = AccessBreak; wp.enabled = 1; wp.adr = ms; wp.many = 4; wp.tsize = 1; wp.acc = 2; wp.rcount = wp.ocount = 1; bp.next = &wp;
    { const u32 a = word(ms); any.adr = ~0u; goStep(GoForBreak, 0, &any); CHECK(word(ms) == a + 1, "ms %u -> %u at %08X", a, word(ms), any.adr); }
    wp.recalc = 1; wp.expr = &wp; exprResult = 0; { std::thread stop([&] { Sleep(600); goStep(StopRun, 0, nullptr); }); any.adr = ~0u; goStep(GoForBreak, 0, &any); stop.join(); CHECK(exprCalls > 1, "%d evaluations", exprCalls); }
    wp.enabled = 0;

    // 執行中:讀記憶體可以、讀暫存器不行,Stop 立即生效
    {
        u32 rc = 99; std::thread go([&] { Addr a{~0u}; rc = goStep(GoForBreak, 0, &a); });
        Sleep(300); const u32 a = word(ms); Sleep(500); const u32 b = word(ms); CoreRegs r;
        CHECK(b > a + 300 && b < a + 800, "ms %u -> %u in 0.5 s", a, b); CHECK(allReg(Read, &r) == NoAccess);
        const auto t = std::chrono::steady_clock::now(); goStep(StopRun, 0, nullptr); go.join();
        CHECK(rc == 0, "stop took %lld ms", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count());
        const u32 c = word(ms); Sleep(200); CHECK(word(ms) == c);
    }
    // 執行中加入的中斷點立即生效;執行中移除後不再停止
    {
        bp.enabled = 0; bp.rcount = 1; Addr f{func}, a{~0u}; u32 rc = 99; std::atomic<bool> ended = false;
        std::thread go([&] { rc = goStep(GoForBreak, 0, &a); ended = true; });
        Sleep(300); CHECK(!ended); bp.enabled = 1; bpInfo(BpSet, &f);
        for (int i = 0; i < 300 && !ended; i++) Sleep(10);
        const bool hit = ended; if (!hit) goStep(StopRun, 0, nullptr);
        go.join(); CHECK(hit && rc == 0 && a.adr == func, "%08X", a.adr);
        bp.rcount = 1000000; a.adr = ~0u; ended = false;
        std::thread again([&] { goStep(GoForBreak, 0, &a); ended = true; });
        const volatile auto& left = bp.rcount; for (int i = 0; i < 300 && left == 1000000; i++) Sleep(10);
        Sleep(20); bpInfo(BpKill, &f); bp.enabled = 0; const auto n = left; Sleep(800);
        CHECK(n < 1000000 && left == n && !ended, "%d passes before removal", int(1000000 - n)); goStep(StopRun, 0, nullptr); again.join(); bp.rcount = 1;
    }
    // 寫入 RAM、周邊與暫存器
    { u32 v = 0x12345678; Addr a{ms}; CHECK(memAcc(Write, reinterpret_cast<u8*>(&v), &a, 4) == 0 && word(ms) == v); }
    if (!strncmp(argv[3], "STM32L4", 7)) { const u32 odr = 0x48000414, old = word(odr); u32 v = old ^ 0x40; { Addr a{odr}; CHECK(memAcc(Write, reinterpret_cast<u8*>(&v), &a, 4) == 0 && word(odr) == v, "GPIOB ODR %08X -> %08X", old, word(odr)); } }
    { Value v{}; v.u32 = 0xCAFE; CHECK(regAcc(Write, 3, &v) == 0); CoreRegs r; allReg(Read, &r); CHECK(r.r[3] == 0xCAFE); r.r[4] = 0xBEEF; CHECK(allReg(Write, &r) == 0); allReg(Read, &r); CHECK(r.r[4] == 0xBEEF && r.r[13] == r.msp); FpuRegs s; CHECK(allReg(ReadFpu, &s) == 0); }
    view.get(nullptr, 0); view.get(view.item, int(0x80000000)); for (int i = 0; i < view.items; i++) { view.get(&view.item[i], i); if (i < 4 || (i > 14 && i < 32)) printf("     %-10.16s %s\n", view.item[i].name, view.item[i].text); }
    init(ExecItem | ResetTarget, nullptr); CHECK(pc() == reset);
    init(ExecItem | Uninit, nullptr);
    { CoreRegs r; CHECK(allReg(Read, &r) == NoTarget); }
    // 只燒錄(Keil 的 Download):結束後模擬器自行執行
    CHECK(init(InitFeatures, &supp) == 0); init(InitItem | FlashInit, nullptr); CHECK(init(InitItem | FlashStart, nullptr) == 0); init(ExecItem | Uninit, nullptr);
    Sleep(300); CHECK(init(InitFeatures, &supp) == 0); init(ExecItem | ResetTarget, nullptr); CHECK(pc() == reset); init(ExecItem | Uninit, nullptr);
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
