#include "realla.h"
#include <QCoreApplication>
#include <QFile>
#include <QSaveFile>
#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <setupapi.h>
#include <devguid.h>
#include <winusb.h>
#endif

RealLa::RealLa(QObject* p) : QObject(p) { for (int i = 0; i < Channels; i++) { ch[size_t(i)].port = -1; ch[size_t(i)].pin = i; ch[size_t(i)].name = "LA_CH" + std::to_string(i + 1); } }
void RealLa::begin(int hz, const Trigger& t) {
    std::lock_guard l(mtx); rate = hz; samples = origin = endAt = loaded = 0; full = done = false; trig = t; armed = t.ch >= 0; triggerPs = -1; generation++;
    for (auto& c : ch) c.edges.clear();
}
void RealLa::clear() {
    std::lock_guard l(mtx); full = false; generation++; if (!armed) triggerPs = -1;
    for (auto& c : ch) c.edges.clear();
    if (!active) { samples = origin = loaded = 0; return; }
    if (samples) for (auto& c : ch) c.edges.push_back({nowPs(), last >> c.pin & 1 ? Level::High : Level::Low});
}
/// 丟棄取樣 from 之前的記錄,並以它為時間 0
void RealLa::prune(u64 from) {
    if (from <= origin) return;
    const u64 cut = psAt(from - origin);
    for (auto& c : ch) {
        auto it = std::upper_bound(c.edges.begin(), c.edges.end(), cut, [](u64 v, const Edge& e) { return v < e.ps; });
        if (it == c.edges.begin()) continue;
        const Level l = std::prev(it)->level; c.edges.erase(c.edges.begin(), std::prev(it));
        for (auto& e : c.edges) e.ps = e.ps > cut ? e.ps - cut : 0;
        c.edges[0] = {0, l};
    }
    origin = from; generation++;
}
void RealLa::ingest(const u8* p, size_t n) {
    std::lock_guard l(mtx);
    if (!n || full || done) return;
    size_t i = 0;
    if (!samples) { last = p[0]; for (auto& c : ch) c.edges.push_back({0, last >> c.pin & 1 ? Level::High : Level::Low}); }
    const u64 before = u64(trig.before * rate);
    if (endAt && samples + n >= endAt) { n = size_t(endAt - samples); done = true; }
    while (i < n) {
        for (u64 same = last * 0x0101010101010101ull, v; i + 8 <= n; i += 8) { std::memcpy(&v, p + i, 8); if (v != same) break; }      // 大部分取樣沒有變化
        while (i < n && p[i] == last) i++;
        if (i >= n) break;
        const u8 diff = p[i] ^ last; last = p[i]; const u64 at = samples + i;
        if (armed && diff >> trig.ch & 1 && (trig.edge == Trigger::Any || (trig.edge == Trigger::Rise) == bool(last >> trig.ch & 1))) {
            prune(at > before ? at - before : 0); armed = false; triggerPs = double(psAt(at - origin)); generation++;
            if (trig.after > 0) { endAt = at + std::max<u64>(1, u64(trig.after * rate)); if (samples + n >= endAt) { n = size_t(endAt - samples); done = true; } }
        }
        const u64 t = psAt(at - origin);
        for (auto& c : ch) if (diff >> c.pin & 1) c.edges.push_back({t, last >> c.pin & 1 ? Level::High : Level::Low});
        i++;
    }
    samples += n;
    if (armed && samples - origin > 2 * before + u64(rate)) prune(samples - before);          // 等待時只保留觸發前需要的長度
    size_t total = 0; for (const auto& c : ch) total += c.edges.size();
    full = total > EdgeLimit;
}
// 檔案:標頭、取樣率、總長度、觸發時間,接著各通道的邊緣數與 (時間 << 1 | 電位)
static constexpr char FileMagic[8] = {'M', 'C', 'U', 'L', 'A', '0', '0', '1'};
void RealLa::save(const QString& path) {
    QSaveFile f(path); if (!f.open(QIODevice::WriteOnly)) throw std::runtime_error(f.errorString().toStdString());
    std::lock_guard l(mtx); auto put = [&](const void* d, size_t n) { f.write(static_cast<const char*>(d), qint64(n)); };
    const u64 head[2] = {u64(rate), nowPs()}; put(FileMagic, 8); put(head, 16); put(&triggerPs, 8);
    for (const auto& c : ch) { const u64 n = c.edges.size(); put(&n, 8); std::vector<u64> v; v.reserve(n); for (const Edge& e : c.edges) v.push_back(e.ps << 1 | u64(e.level == Level::High)); put(v.data(), v.size() * 8); }
    if (!f.commit()) throw std::runtime_error(f.errorString().toStdString());
}
void RealLa::open(const QString& path) {
    QFile f(path); if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error(f.errorString().toStdString());
    auto bad = [] { return std::runtime_error("檔案不是 LA 記錄,或內容已損毀"); };
    auto get = [&](void* d, size_t n) { if (f.read(static_cast<char*>(d), qint64(n)) != qint64(n)) throw bad(); };
    char m[8]; u64 head[2]; double trg; get(m, 8); if (std::memcmp(m, FileMagic, 8)) throw bad();
    get(head, 16); get(&trg, 8); if (!head[0] || head[0] > 1'000'000'000 || head[1] >> 62 || !(trg >= -1 && trg <= double(head[1]))) throw bad();
    std::array<std::vector<Edge>, Channels> in;
    for (auto& e : in) {
        u64 n; get(&n, 8); if (n > EdgeLimit * 2 || qint64(n) * 8 > f.bytesAvailable()) throw bad();
        std::vector<u64> v(n); get(v.data(), n * 8); e.reserve(n);
        for (u64 x : v) { if ((x >> 1) > head[1] || (!e.empty() && (x >> 1) < e.back().ps)) throw bad(); e.push_back({x >> 1, x & 1 ? Level::High : Level::Low}); }
    }
    std::lock_guard l(mtx); rate = int(head[0]); loaded = head[1]; triggerPs = trg; armed = false; samples = origin = 0; generation++;
    for (size_t k = 0; k < Channels; k++) ch[k].edges = std::move(in[k]);
}
bool RealLa::start(int hz, const Trigger& t) {
    if (active) return false;
    if (worker.joinable()) worker.join();
    begin(hz, t); quit = false; active = true;
    worker = std::thread([this, hz] { const QString e = run(hz); active = false; emit finished(e); });
    return true;
}
void RealLa::stop() { quit = true; if (worker.joinable()) worker.join(); }

#ifdef _WIN32
namespace {
/// 已接上且使用 WinUSB 的裝置路徑;found 表示裝置存在(可能沒有驅動)
std::vector<std::wstring> devicePaths(bool& found) {
    std::vector<std::wstring> out; found = false;
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA d{}; d.cbSize = sizeof d;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
        wchar_t id[300];
        if (!SetupDiGetDeviceInstanceIdW(set, &d, id, 300, nullptr) || _wcsnicmp(id, L"USB\\VID_04B4&PID_8613\\", 22)) continue;
        found = true;
        HKEY k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (k == INVALID_HANDLE_VALUE) continue;
        wchar_t g[512]{}; DWORD n = sizeof g - 4;
        if (!RegQueryValueExW(k, L"DeviceInterfaceGUIDs", nullptr, nullptr, reinterpret_cast<BYTE*>(g), &n))
            for (const wchar_t* p = g; *p; p += wcslen(p) + 1) { std::wstring s = id; for (auto& c : s) if (c == L'\\') c = L'#'; out.push_back(L"\\\\?\\" + s + L"#" + p); }
        RegCloseKey(k);
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}
struct Usb {
    HANDLE f = INVALID_HANDLE_VALUE; WINUSB_INTERFACE_HANDLE h = nullptr;
    bool open() {
        bool any; DWORD err = 0;
        for (const auto& p : devicePaths(any)) {
            f = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
            if (f == INVALID_HANDLE_VALUE) { err = GetLastError(); continue; }
            if (WinUsb_Initialize(f, &h)) return true;
            err = GetLastError(); h = nullptr; CloseHandle(f); f = INVALID_HANDLE_VALUE;
        }
        SetLastError(err); return false;
    }
    void close() { if (h) WinUsb_Free(h); if (f != INVALID_HANDLE_VALUE) CloseHandle(f); h = nullptr; f = INVALID_HANDLE_VALUE; }
    ~Usb() { close(); }
    bool control(u8 type, u8 req, u16 value, void* data, u16 n) { ULONG got; WINUSB_SETUP_PACKET s{type, req, value, 0, n}; return WinUsb_ControlTransfer(h, s, static_cast<PUCHAR>(data), n, &got, nullptr) && got == n; }
    std::wstring product() {
        USB_DEVICE_DESCRIPTOR d{}; ULONG n; wchar_t b[128]{};
        if (!WinUsb_GetDescriptor(h, USB_DEVICE_DESCRIPTOR_TYPE, 0, 0, reinterpret_cast<PUCHAR>(&d), sizeof d, &n) || !d.iProduct) return {};
        if (!WinUsb_GetDescriptor(h, USB_STRING_DESCRIPTOR_TYPE, d.iProduct, 0x409, reinterpret_cast<PUCHAR>(b), sizeof b - 2, &n)) return {};
        return b + 1;
    }
};
}
static QString devText(HDEVINFO set, SP_DEVINFO_DATA& d, DWORD id) { wchar_t b[400]{}; return SetupDiGetDeviceRegistryPropertyW(set, &d, id, nullptr, reinterpret_cast<BYTE*>(b), sizeof b - 2, nullptr) ? QString::fromWCharArray(b) : QString(); }
RealLa::Status RealLa::status() {
    Status s; HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT); if (set == INVALID_HANDLE_VALUE) return s;
    SP_DEVINFO_DATA d{}; d.cbSize = sizeof d;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
        wchar_t id[300]; if (!SetupDiGetDeviceInstanceIdW(set, &d, id, 300, nullptr) || _wcsnicmp(id, L"USB\\VID_04B4&PID_8613\\", 22)) continue;
        s.found = true; s.where = devText(set, d, SPDRP_LOCATION_INFORMATION); s.driver = devText(set, d, SPDRP_SERVICE).compare("WinUSB", Qt::CaseInsensitive) == 0;
        s.firmware = QString::fromWCharArray(id).endsWith("CYPRESS_FX2", Qt::CaseInsensitive); break;      // fx2lafw 執行後回報的序號
    }
    SetupDiDestroyDeviceInfoList(set); return s;
}
QStringList RealLa::comPorts() {
    QStringList out; HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT); if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA d{}; d.cbSize = sizeof d;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
        HKEY k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ); if (k == INVALID_HANDLE_VALUE) continue;
        wchar_t b[64]{}; DWORD n = sizeof b - 2; const bool ok = !RegQueryValueExW(k, L"PortName", nullptr, nullptr, reinterpret_cast<BYTE*>(b), &n); RegCloseKey(k);
        const QString port = QString::fromWCharArray(b); if (!ok || !port.startsWith("COM")) continue;
        QString name = devText(set, d, SPDRP_FRIENDLYNAME); name.remove("(" + port + ")"); out << port + " " + name.trimmed();
    }
    SetupDiDestroyDeviceInfoList(set); std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return a.section(' ', 0, 0).mid(3).toInt() < b.section(' ', 0, 0).mid(3).toInt(); }); return out;
}
QString RealLa::run(int hz) {
    bool found; const auto paths = devicePaths(found);
    if (!found) return "沒有偵測到實體 LA。請檢查 USB 線與 POW 燈。";
    if (paths.empty()) return "實體 LA 沒有 WinUSB 驅動,請先用 Zadig 為 04B4:8613 安裝。";
    Usb u;
    if (!u.open()) return QStringLiteral("無法開啟實體 LA(錯誤 %1)。請先關閉 PulseView 等使用中的程式。").arg(GetLastError());
    if (u.product() != L"fx2lafw") {                                // 剛插上:先把韌體載入 RAM
        QFile fw(QCoreApplication::applicationDirPath() + "/fx2lafw-cypress-fx2.fw");
        if (!fw.open(QIODevice::ReadOnly)) return "找不到 LA 韌體 fx2lafw-cypress-fx2.fw";
        QByteArray d = fw.readAll(); u8 hold = 1;
        bool ok = d.size() <= 16384 && u.control(0x40, 0xA0, 0xE600, &hold, 1);
        for (int o = 0; ok && o < d.size(); o += 2048) ok = u.control(0x40, 0xA0, u16(o), d.data() + o, u16(std::min<qsizetype>(2048, d.size() - o)));
        if (!ok) return "載入 LA 韌體失敗,請重新插拔 LA 後再試。";
        hold = 0; u.control(0x40, 0xA0, 0xE600, &hold, 1); u.close();
        ok = false; Sleep(1000);
        for (int i = 0; i < 40 && !quit && !ok; i++) { if (u.open()) { ok = u.product() == L"fx2lafw"; if (!ok) u.close(); } if (!ok) Sleep(250); }
        if (quit) return {};
        if (!ok) return "LA 載入韌體後沒有重新出現,請重新插拔後再試。";
    }
    constexpr u8 pipe = 0x82; UCHAR on = 1; ULONG ms = 50;
    WinUsb_SetPipePolicy(u.h, pipe, PIPE_TRANSFER_TIMEOUT, sizeof ms, &ms);
    { std::vector<u8> junk(16384); ULONG n; for (int i = 0; i < 20 && WinUsb_ReadPipe(u.h, pipe, junk.data(), ULONG(junk.size()), &n, nullptr) && n; i++) {} }     // 清掉上次殘留的取樣
    ms = 0; WinUsb_SetPipePolicy(u.h, pipe, PIPE_TRANSFER_TIMEOUT, sizeof ms, &ms); WinUsb_SetPipePolicy(u.h, pipe, RAW_IO, 1, &on);
    // 晶片緩衝只有 2 KB:同時排入多個讀取,電腦短暫忙碌時才不會中斷
    struct Read { std::vector<u8> buf; OVERLAPPED ov{}; bool queued = false; };
    std::vector<Read> q(32); const size_t size = std::clamp<size_t>(size_t(hz) / 100 / 512 * 512, 512, 131072); QString error;
    auto submit = [&](Read& r) { ResetEvent(r.ov.hEvent); r.queued = WinUsb_ReadPipe(u.h, pipe, r.buf.data(), ULONG(size), nullptr, &r.ov) || GetLastError() == ERROR_IO_PENDING; return r.queued; };
    for (auto& r : q) { r.buf.resize(size); r.ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr); if (!submit(r)) error = "LA 讀取失敗"; }
    const bool fast = 48'000'000 % hz == 0; const int delay = (fast ? 48'000'000 : 30'000'000) / hz - 1;
    u8 cmd[3] = {u8(fast ? 0x40 : 0), u8(delay >> 8), u8(delay)};
    if (error.isEmpty() && !u.control(0x40, 0xB1, 0, cmd, 3)) error = "LA 無法開始擷取";
    for (size_t i = 0; error.isEmpty() && !quit; i = (i + 1) % q.size()) {
        int waited = 0; DWORD w;
        while ((w = WaitForSingleObject(q[i].ov.hEvent, 100)) == WAIT_TIMEOUT && !quit && ++waited < 15) {}
        if (quit) break;
        ULONG n = 0;
        if (w != WAIT_OBJECT_0) error = "LA 停止送出資料:取樣率可能太高,請降低後重試。";
        else if (!WinUsb_GetOverlappedResult(u.h, &q[i].ov, &n, FALSE)) { q[i].queued = false; error = "LA 連線中斷,請檢查 USB 線。"; }
        else { q[i].queued = false; ingest(q[i].buf.data(), n); if (done) break; if (full) error = "LA 記錄已滿,已停止擷取。"; else if (!submit(q[i])) error = "LA 連線中斷,請檢查 USB 線。"; }
    }
    WinUsb_AbortPipe(u.h, pipe);
    for (auto& r : q) { ULONG n; if (r.queued) WinUsb_GetOverlappedResult(u.h, &r.ov, &n, TRUE); CloseHandle(r.ov.hEvent); }      // 緩衝區釋放前須等所有讀取結束
    return error;
}
#else
RealLa::Status RealLa::status() { return {}; }
QStringList RealLa::comPorts() { return {}; }
QString RealLa::run(int) { return "實體 LA 目前只支援 Windows。"; }
#endif
