#include "sdcard.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>
#include <utility>
#include <stdexcept>
namespace fs = std::filesystem;

// ================================================================ 由資料夾製作 FAT32
namespace {
constexpr u32 Sector = 512, PartStart = 2048, Reserved = 32;
constexpr u64 Unit = 512 * 1024, MaxContent = 1ull << 30, MaxImage = 2ull << 30;
constexpr u16 Date = (2025 - 1980) << 9 | 1 << 5 | 1;
std::string utf8(const fs::path& p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }
std::runtime_error failure(const fs::path& p, const char* why) { return std::runtime_error(utf8(p) + ":" + why); }

struct Node { fs::path path; std::u16string name; bool dir = false; u64 size = 0; std::vector<Node> sub{}; };
struct Scan { u64 bytes = 0; size_t files = 0, entries = 0; };

void scan(Node& n, Scan& s) {
    for (const auto& e : fs::directory_iterator(n.path)) {
        Node c{e.path(), e.path().filename().u16string()};
        if (e.is_symlink() || c.name == u"System Volume Information" || c.name == u"$RECYCLE.BIN") continue;
        c.dir = e.is_directory();
        if (!c.dir && !e.is_regular_file()) continue;
        if (++s.entries > 20000) throw failure(n.path, "檔案超過 20000 個,無法放入模擬的 SD 卡");
        if (c.dir) scan(c, s); else { c.size = e.file_size(); s.bytes += c.size; s.files++; }
        if (s.bytes > MaxContent) throw failure(n.path, "內容超過 1 GB,無法放入模擬的 SD 卡");
        n.sub.push_back(std::move(c));
    }
    std::sort(n.sub.begin(), n.sub.end(), [](const Node& a, const Node& b) { return a.name < b.name; });
}

class Fat32 {
public:
    Fat32(std::vector<u8>& d, u32 perCluster) : d(d), spc(perCluster), total(u32(d.size() / Sector) - PartStart) {
        for (fatSize = 1;;) {
            clusters = (total - Reserved - 2 * fatSize) / spc;
            const u32 need = ((clusters + 2) * 4 + Sector - 1) / Sector;
            if (need <= fatSize) break;
            fatSize = need;
        }
    }
    void directory(const Node& n, u32 self, u32 parent, bool root) {
        std::vector<u8> t; std::set<std::string> used;
        if (root) entry(t, "MCUSIM     ", 8, 0, 0);
        else { entry(t, ".          ", 0x10, self, 0); entry(t, "..         ", 0x10, parent, 0); }
        for (const Node& c : n.sub) {
            const std::string s = shortName(c.name, used);
            longName(t, c.name, s);
            if (c.dir) { const u32 k = alloc(tableSize(c, false)); entry(t, s, 0x10, k, 0); directory(c, k, root ? 0 : self, false); continue; }
            u32 k = 0;
            if (c.size) {
                k = alloc(c.size);
                std::ifstream f(c.path, std::ios::binary);
                if (!f.read(reinterpret_cast<char*>(&d[at(k)]), std::streamsize(c.size))) throw failure(c.path, "無法讀取");
            }
            entry(t, s, 0x20, k, u32(c.size));
        }
        std::copy(t.begin(), t.end(), d.begin() + i64(at(self)));
    }
    /// 目錄所需的位元組數(長檔名每 13 字多一筆)
    static u64 tableSize(const Node& n, bool root) { u64 k = root ? 2 : 3; for (const Node& c : n.sub) k += 1 + (c.name.size() + 12) / 13; return k * 32; }
    u32 alloc(u64 bytes) {
        const u32 cb = spc * Sector, n = u32(std::max<u64>(1, (bytes + cb - 1) / cb)), first = free;
        if (n > clusters + 2 - free) throw std::runtime_error("SD 卡空間不足");
        for (u32 i = 0; i < n; i++) fat(first + i, i + 1 < n ? first + i + 1 : 0x0FFFFFFF);
        free += n;
        return first;
    }
    void finish() {
        fat(0, 0x0FFFFFF8); fat(1, 0x0FFFFFFF);
        u8* p = &d[446];                                            // MBR:一個 FAT32 (LBA) 分割區
        const u8 chs[] = {0, 0xFE, 0xFF, 0xFF, 0x0C, 0xFE, 0xFF, 0xFF}; std::memcpy(p, chs, 8); put(446 + 8, PartStart, 4); put(446 + 12, total, 4); put(510, 0xAA55, 2);
        for (u32 s : {0u, 6u}) {
            const size_t b = size_t(PartStart + s) * Sector;
            std::memcpy(&d[b], "\xEB\x58\x90MSWIN4.1", 11); put(b + 11, Sector, 2); d[b + 13] = u8(spc); put(b + 14, Reserved, 2); d[b + 16] = 2; d[b + 21] = 0xF8;
            put(b + 24, 63, 2); put(b + 26, 255, 2); put(b + 28, PartStart, 4); put(b + 32, total, 4); put(b + 36, fatSize, 4); put(b + 44, 2, 4); put(b + 48, 1, 2); put(b + 50, 6, 2);
            d[b + 64] = 0x80; d[b + 66] = 0x29; put(b + 67, 0x20250101, 4); std::memcpy(&d[b + 71], "MCUSIM     FAT32   ", 19); put(b + 510, 0xAA55, 2);
            put(b + 512, 0x41615252, 4); put(b + 512 + 484, 0x61417272, 4); put(b + 512 + 488, clusters + 2 - free, 4); put(b + 512 + 492, free, 4); put(b + 512 + 510, 0xAA55, 2);
        }
        std::copy_n(d.begin() + i64(fatAt), size_t(fatSize) * Sector, d.begin() + i64(fatAt + size_t(fatSize) * Sector));
    }
private:
    std::vector<u8>& d; u32 spc, total, fatSize = 1, clusters = 0, free = 2; const size_t fatAt = size_t(PartStart + Reserved) * Sector;
    void put(size_t a, u32 v, int n) { for (int i = 0; i < n; i++) d[a + size_t(i)] = u8(v >> i * 8); }
    void fat(u32 c, u32 v) { put(fatAt + size_t(c) * 4, v, 4); }
    size_t at(u32 c) const { return (size_t(PartStart + Reserved) + 2ull * fatSize + size_t(c - 2) * spc) * Sector; }
    static void entry(std::vector<u8>& t, const std::string& name, u8 attr, u32 cluster, u32 size) {
        u8 e[32]{}; std::memcpy(e, name.data(), 11); e[11] = attr; e[16] = e[18] = e[24] = u8(Date); e[17] = e[19] = e[25] = u8(Date >> 8);
        e[20] = u8(cluster >> 16); e[21] = u8(cluster >> 24); e[26] = u8(cluster); e[27] = u8(cluster >> 8); for (int i = 0; i < 4; i++) e[28 + i] = u8(size >> i * 8);
        t.insert(t.end(), e, e + 32);
    }
    /// 8.3 檔名(11 字元、不含點);與原名不同或重複時以 ~N 區分
    static std::string shortName(const std::u16string& n, std::set<std::string>& used) {
        bool exact = true;
        auto clean = [&](const std::u16string& s, size_t max) {
            std::string o;
            for (char16_t c : s) {
                if (c == ' ' || c == '.') { exact = false; continue; }
                const bool ok = c < 128 && (std::isalnum(int(c)) || std::strchr("$%'-_@~`!(){}^#&", int(c)));
                if (!ok) exact = false;
                if (o.size() == max) { exact = false; break; }
                o += ok ? char(std::toupper(int(c))) : '_';
            }
            return o;
        };
        const size_t dot = n.rfind(u'.'); const bool ext = dot != std::u16string::npos && dot > 0;
        std::string b = clean(ext ? n.substr(0, dot) : n, 8), e = ext ? clean(n.substr(dot + 1), 3) : "";
        if (b.empty()) { b = "_"; exact = false; }
        e.resize(3, ' ');
        auto full = [&](std::string s) { s.resize(8, ' '); return s + e; };
        std::string r = full(b);
        for (int i = 1; !exact || used.count(r); i++) { const std::string tail = "~" + std::to_string(i); r = full(b.substr(0, 8 - tail.size()) + tail); exact = true; }
        used.insert(r);
        return r;
    }
    static void longName(std::vector<u8>& t, const std::u16string& n, const std::string& s) {
        std::string plain = s.substr(0, s.find_last_not_of(' ', 7) + 1); if (s[8] != ' ') plain += "." + s.substr(8, s.find_last_not_of(' ') - 7);
        if (std::u16string(plain.begin(), plain.end()) == n) return;
        u8 sum = 0; for (char c : s) sum = u8((sum >> 1 | sum << 7) + u8(c));
        static const int pos[] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30}; const size_t parts = (n.size() + 12) / 13;
        for (size_t k = parts; k--;) {
            u8 e[32]{}; e[0] = u8((k + 1) | (k + 1 == parts ? 0x40 : 0)); e[11] = 0x0F; e[13] = sum;
            for (size_t i = 0; i < 13; i++) { const size_t j = k * 13 + i; const u16 c = j < n.size() ? u16(n[j]) : j == n.size() ? 0 : 0xFFFF; e[pos[i]] = u8(c); e[pos[i] + 1] = u8(c >> 8); }
            t.insert(t.end(), e, e + 32);
        }
    }
};
}

std::shared_ptr<SdCard> SdCard::open(const fs::path& path) try {
    auto c = std::make_shared<SdCard>();
    if (fs::is_directory(path)) {
        Node root{path, {}, true}; Scan s; scan(root, s);
        u64 size = std::max<u64>(64ull << 20, (s.bytes + s.bytes / 4 + s.entries * 4096 + (16ull << 20)) / Unit * Unit);
        const u32 perCluster = size >= 320ull << 20 ? 8 : 1;
        c->disk.assign(size, 0); c->files = s.files;
        Fat32 f(c->disk, perCluster);
        const u32 first = f.alloc(Fat32::tableSize(root, true));
        f.directory(root, first, 0, true); f.finish();
        return c;
    }
    const u64 size = fs::file_size(path);
    if (!size) throw failure(path, "映像檔是空的");
    if (size > MaxImage) throw failure(path, "映像檔超過 2 GB");
    c->disk.assign((size + Unit - 1) / Unit * Unit, 0);
    std::ifstream f(path, std::ios::binary);
    if (!f.read(reinterpret_cast<char*>(c->disk.data()), std::streamsize(size))) throw failure(path, "無法讀取");
    return c;
} catch (const fs::filesystem_error& e) { throw failure(path, e.code() == std::errc::no_such_file_or_directory ? "找不到檔案或資料夾" : "無法讀取"); }

void SdCard::save(const fs::path& path) const {
    std::ofstream f(path, std::ios::binary); f.write(reinterpret_cast<const char*>(disk.data()), std::streamsize(disk.size()));
    if (!f.flush()) throw failure(path, "無法寫入");
}

// ================================================================ 卡片的命令與狀態
void SdCard::powerOn() { state = Idle; app = v2 = wide = fast = multi = more = false; error = 0; readyAt = busyUntil = 0; special.clear(); }
SdCard::Reply SdCard::command(u32 cmd, u32 arg, u64 ps) {
    constexpr u32 Rca = 0x1234; const bool acmd = std::exchange(app, false), mine = arg >> 16 == Rca;
    if (state == Prg && ps >= busyUntil) state = Tran;
    const State was = state;
    auto st = [&] { return error | u32(was) << 9 | (was == Prg ? 0 : 0x100) | (app || acmd ? 0x20 : 0); };
    auto r1 = [&] { Reply r{Reply::Short, {st()}}; error = 0; return r; };
    auto illegal = [&] { error |= 1u << 22; return Reply{}; };      // 不回應;下一個回應帶有 ILLEGAL_COMMAND
    auto send = [&](std::vector<u8> b) { const Reply r = r1(); special = std::move(b); multi = false; more = true; state = Data; return r; };
    auto range = [&](u32 a) { if (a < sectors()) return true; error |= 1u << 31; return false; };
    if (acmd) switch (cmd) {
        case 41: {
            if (state != Idle) return illegal();
            const u32 volts = arg & 0x00FF8000;
            if (volts && !readyAt) readyAt = ps + 10'000'000'000;    // 內部初始化約 10 ms
            const bool ok = volts && v2 && (arg & 1u << 30) && ps >= readyAt;     // SDHC:須先 CMD8,且主機支援高容量
            if (ok) state = Ready;
            return {Reply::NoCrc, {0x00FF8000u | (ok ? 0xC0000000u : 0)}};
        }
        case 6: if (state != Tran) return illegal(); wide = (arg & 3) == 2; return r1();
        case 13: { if (state != Tran) return illegal(); std::vector<u8> b(64); b[0] = wide ? 0x80 : 0; return send(b); }
        case 23: case 42: if (state != Tran) return illegal(); return r1();
        case 51: if (state != Tran) return illegal(); return send({0x02, 0x35, 0x80, 0, 0, 0, 0, 0});
    }
    switch (cmd) {
    case 0: powerOn(); return {};
    case 8: if (state != Idle || (arg >> 8 & 15) != 1) return illegal(); v2 = true; return {Reply::Short, {arg & 0xFFF}};
    case 55: if (state == Idle ? arg >> 16 != 0 : !mine) return illegal(); app = true; return r1();
    case 2: if (state != Ready) return illegal(); state = Ident; return {Reply::Long, {0x03534D4D, 0x43555344, 0x10000000, 0x01019100}};
    case 3: if (state != Ident && state != Stby) return illegal(); { const u32 s = st(); state = Stby; return {Reply::Short, {Rca << 16 | (s & 0x1FFF)}}; }
    case 9: { if (state != Stby || !mine) return illegal(); const u32 n = u32(disk.size() / Unit) - 1; return {Reply::Long, {0x400E0032, 0x5B590000 | n >> 16, n << 16 | 0x7F80, 0x0A400000}}; }
    case 10: if (state != Stby || !mine) return illegal(); return {Reply::Long, {0x03534D4D, 0x43555344, 0x10000000, 0x01019100}};
    case 7: if (mine) { if (state != Stby && state != Dis) return illegal(); const Reply r = r1(); state = Tran; return r; } if (state == Tran || state == Data) state = Stby; return {};
    case 13: if (state < Stby || !mine) return illegal(); return r1();
    case 6: { if (state != Tran) return illegal(); std::vector<u8> b(64); b[1] = 100; for (int i = 2; i < 14; i += 2) { b[size_t(i)] = 0x80; b[size_t(i) + 1] = 1; } b[13] = 3; const bool hs = (arg & 15) == 1; b[16] = hs; if (arg >> 31) fast = hs; return send(b); }
    case 16: if (state != Tran) return illegal(); if (arg != 512) error |= 1u << 29; return r1();
    case 17: case 18: { if (state != Tran) return illegal(); if (!range(arg)) return r1(); const Reply r = r1(); special.clear(); lba = arg; multi = cmd == 18; more = true; state = Data; return r; }
    case 24: case 25: { if (state != Tran) return illegal(); if (!range(arg)) return r1(); const Reply r = r1(); lba = arg; multi = cmd == 25; state = Rcv; return r; }
    case 12: { if (state != Data && state != Rcv) return illegal(); const Reply r = r1(); more = false; if (state == Rcv) program(ps, 250); else state = Tran; return r; }
    case 32: case 33: if (state != Tran) return illegal(); if (range(arg)) (cmd == 32 ? eraseA : eraseB) = arg; return r1();
    case 38: { if (state != Tran) return illegal(); const Reply r = r1(); if (eraseA <= eraseB) std::fill(disk.begin() + i64(eraseA) * 512, disk.begin() + (i64(eraseB) + 1) * 512, u8(0)); program(ps, 2000); return r; }
    }
    return illegal();
}
std::vector<u8> SdCard::sendBlock() {
    if (!special.empty()) { more = false; state = Tran; return std::exchange(special, {}); }
    std::vector<u8> b(512);
    if (lba < sectors()) std::copy_n(disk.begin() + i64(lba) * 512, 512, b.begin()); else error |= 1u << 31;
    lba++;
    if (!multi) { more = false; state = Tran; }
    return b;
}
void SdCard::storeBlock(const std::vector<u8>& b, u64 ps) {
    if (lba < sectors()) std::copy_n(b.begin(), std::min<size_t>(b.size(), 512), disk.begin() + i64(lba) * 512); else error |= 1u << 31;
    lba++;
    if (!multi) program(ps, 250);
}

// ================================================================ SDMMC 控制器
enum : u32 { CCRCFAIL = 1, DCRCFAIL = 2, CTIMEOUT = 4, DTIMEOUT = 8, TXUNDERR = 16, RXOVERR = 32, CMDREND = 64, CMDSENT = 128, DATAEND = 256, DBCKEND = 1024 };
constexpr double Forever = 1e300;

void Sdmmc::reset() { Periph::reset(); sta = 0; fifo.clear(); cmdOn = false; dp = Off; dcount = blockLeft = moved = 0; gap = 0; fresh = false; ready.fill(0); }
double Sdmmc::cyclesPerClock() {
    const u32 c = reg(4); const double src = m.rcc->kernelClock(*this);
    if ((reg(0) & 3) != 3 || !(c >> 8 & 1) || src <= 0) return 0;
    return m.rcc->hclk / (c >> 10 & 1 ? src : src / ((c & 255) + 2));
}
u32 Sdmmc::status() {
    const size_t n = fifo.size(); const bool r = rx(), run = dp != Off;
    u32 s = sta | (cmdOn ? 1u << 11 : 0) | (run ? r ? 1u << 13 : 1u << 12 : 0);
    if (r) s |= (n >= 8 ? 1u << 15 : 0) | (n >= 32 ? 1u << 17 : 0) | (n ? 1u << 21 : 1u << 19);
    else if (run) s |= (n <= 24 ? 1u << 14 : 0) | (n >= 32 ? 1u << 16 : 0) | (n ? 1u << 20 : 1u << 18);
    return s;
}
u32 Sdmmc::read(u32 off, bool peek) {
    if (off == 0x34) return status();
    if (off == 0x30) return dcount;
    if (off == 0x38) return 0;
    if (off == 0x48) return (reg(0x28) - std::min(moved, reg(0x28)) + 3) / 4;
    if (off < 0x80 || off >= 0xC0) return reg(off);
    if (fifo.empty()) return 0;
    const u32 v = fifo.front();
    if (!peek) { fifo.pop_front(); moved += 4; }
    return v;
}
/// 這四個暫存器寫入後,要隔 3 個 SDMMCCLK 加 2 個 PCLK2 才能再寫(RM0385),太快時硬體會忽略
bool Sdmmc::tooSoon(u32 off, u32 val, u32 mask) {
    const int i = off == 0 ? 0 : off == 4 ? 1 : off == 0x0C ? 2 : off == 0x2C ? 3 : -1;
    if (i < 0) return false;
    if (m.cycles < ready[size_t(i)]) {
        static const char* const names[] = {"POWER", "CLKCR", "CMD", "DCTRL"};
        // 寫入相同的值時,忽略與否沒有差別;CMD 則每次寫入都會送出命令
        if (i == 2 || ((val ^ reg(off)) & mask)) warn(std::string("-gap") + names[i], name + " 連續兩次寫入 " + names[i] + " 的間隔太短(至少 3 個 SDMMC 時脈加 2 個 PCLK2),真實硬體會忽略第二次寫入");
        return true;
    }
    const double src = m.rcc->kernelClock(*this), apb = m.rcc->pclk[2];
    ready[size_t(i)] = m.cycles + u64(std::ceil(m.rcc->hclk * ((src > 0 ? 3 / src : 0) + (apb > 0 ? 2 / apb : 0))));
    return false;
}
void Sdmmc::write(u32 off, u32 val, u32 mask) {
    if (off >= 0x80 && off < 0xC0) {
        if (dp == Off || rx()) return;
        if (fifo.size() >= 32) { warn("-full", name + " FIFO 已滿時寫入,資料遺失"); return; }
        fifo.push_back(val); moved += 4; settle(); return;
    }
    switch (off) {
    case 0x10: case 0x14: case 0x18: case 0x1C: case 0x20: case 0x30: case 0x34: case 0x48: return;
    case 0x38: sta &= ~(val & 0x5FF); return;
    }
    if (tooSoon(off, val, mask)) return;
    Periph::write(off, val, mask);
    if (off == 0x0C && (val & 1u << 10)) {
        if (cmdOn) { warn("-cmd", name + " 前一個命令尚未完成就送出下一個命令"); return; }
        if (!cyclesPerClock()) warn("-clk", name + " 沒有時脈(檢查 POWER、CLKCR.CLKEN 與 48 MHz 時脈),命令不會送出");
        const u32 resp = val >> 6 & 3; cmdOn = true;
        cmdLeft = resp == 3 ? 48 + 8 + 136 : resp == 1 ? 48 + 8 + 48 : 48 + 8;
    }
    if (off == 0x2C) {
        if (!(val & 1)) { dp = Off; return; }
        if (dp != Off) return;
        fifo.clear(); moved = 0; dcount = reg(0x28); timeout = reg(0x24); fresh = true;
        if (!dcount || dcount % blockSize()) { warn("-len", name + " 資料長度 " + std::to_string(dcount) + " 不是區塊大小 " + std::to_string(blockSize()) + " 的倍數"); return; }
        dp = rx() ? WaitR : WaitS; settle();
    }
}
/// 時脈、命令與使用中的資料腳位都已設為 SDMMC 的複用功能 (AF12)
bool Sdmmc::wired() {
    static const int pins[][2] = {{2, 12}, {3, 2}, {2, 8}, {2, 9}, {2, 10}, {2, 11}};
    for (int i = 0; i < 2 + std::min(width(), 4); i++) {
        Gpio* g = m.gpio[size_t(pins[i][0])]; const u32 n = u32(pins[i][1]);
        if ((g->read(0, true) >> n * 2 & 3) != 2 || (g->read(n < 8 ? 0x20 : 0x24, true) >> (n & 7) * 4 & 15) != 12) { warn("-pin", name + " 的腳位 P" + char('A' + pins[i][0]) + std::to_string(n) + " 沒有設為複用功能 AF12"); return false; }
    }
    return true;
}
void Sdmmc::finishCommand() {
    cmdOn = false;
    const u32 c = reg(0x0C), cmd = c & 63, want = c >> 6 & 3; SdCard::Reply r;
    if (card && wired()) {
        const double hz = m.rcc->hclk / cyclesPerClock();
        if (card->identifying() && hz > 400e3 * 1.01) warn("-id", "SD 卡識別階段的時脈為 " + std::to_string(int(hz / 1000)) + " kHz,規格上限為 400 kHz");
        if (hz > card->maxHz() * 1.01) warn("-hz", "SD 時脈 " + std::to_string(int(hz / 1e6)) + " MHz 超過卡片目前模式的上限 " + std::to_string(card->maxHz() / 1000000) + " MHz");
        const bool wasSending = card->sending();
        r = card->command(cmd, reg(8), m.nowPs());
        if (!wasSending && card->sending()) { gap = 100e-6 * hz; fresh = true; }        // 卡片約 100 us 後開始送資料
    }
    if (!(want & 1)) { sta |= CMDSENT; return; }
    if (r.kind == SdCard::Reply::None) { sta |= CTIMEOUT; return; }
    if ((r.kind == SdCard::Reply::Long) != (want == 3)) { warn("-resp", name + " CMD" + std::to_string(cmd) + " 的回應長度設定錯誤"); sta |= CCRCFAIL; return; }
    reg(0x10) = r.kind == SdCard::Reply::Short ? cmd : 63;
    for (u32 i = 0; i < (want == 3 ? 4u : 1u); i++) reg(0x14 + i * 4) = r.r[i];
    sta |= r.kind == SdCard::Reply::NoCrc ? CCRCFAIL : CMDREND;      // R3 沒有 CRC,硬體會回報 CCRCFAIL
}
void Sdmmc::stop(u32 flag) { sta |= flag; dp = Off; }
void Sdmmc::pump() { if (reg(0x2C) & 8) for (Dma* d : m.dmas) if (d->active) d->pump(); }
/// 不需要時間的狀態轉換
void Sdmmc::settle() {
    if (dp == WaitR && card && card->sending() && gap <= 0) { block = card->sendBlock(); blockLeft = blockSize(); dp = Recv; left = wordTime(); fresh = false; }
    else if (dp == WaitS && card && card->receiving() && !fifo.empty()) { block.clear(); blockLeft = blockSize(); dp = Send; left = wordTime() + 2; }
}
/// 目前的字(或 CRC)已傳完
void Sdmmc::step() {
    if (dp == Recv) {
        if (fifo.size() >= 32) { if (reg(4) >> 14 & 1) { left = wordTime(); return; } stop(RXOVERR); return; }
        const size_t i = blockSize() - blockLeft; u32 v = 0;
        for (size_t k = 0; k < 4; k++) v |= u32(i + k < block.size() ? block[i + k] : 0xFF) << k * 8;
        fifo.push_back(v); blockLeft -= std::min(4u, blockLeft); dcount -= std::min(4u, dcount); pump();
    } else if (dp == Send) {
        if (fifo.empty()) { if (reg(4) >> 14 & 1) { left = wordTime(); return; } stop(TXUNDERR); return; }
        for (int k = 0; k < 4; k++) block.push_back(u8(fifo.front() >> k * 8));
        fifo.pop_front(); blockLeft -= std::min(4u, blockLeft); dcount -= std::min(4u, dcount); pump();
    } else {                                                        // Crc
        const bool bad = card && (width() != card->width() || (rx() && block.size() != blockSize()) || (!rx() && blockSize() != 512));
        if (bad) { warn("-bus", name + " 的匯流排寬度或區塊大小與卡片不一致"); stop(DCRCFAIL); return; }
        if (!card) { stop(DTIMEOUT); return; }
        if (!rx()) card->storeBlock(block, m.nowPs());
        sta |= DBCKEND;
        if (!dcount) { stop(DATAEND); return; }
        dp = rx() ? WaitR : WaitS; timeout = reg(0x24); gap = 50; settle();
        return;
    }
    left = wordTime();
    if (!blockLeft) { dp = Crc; left = rx() ? 18 : 18 + 480; }       // 寫入時卡片忙碌約 20 us
}
double Sdmmc::nextEvent(bool words) {
    double t = Forever;
    if (cmdOn) t = cmdLeft;
    if (card && card->sending() && gap > 0) t = std::min(t, gap);
    if (dp == Crc) t = std::min(t, left);
    if (dp == Recv || dp == Send) t = std::min(t, words ? left : left + wordTime() * (std::min<u32>((blockLeft + 3) / 4, 8 - fifo.size() % 8) - 1));
    if (dp == WaitR || dp == WaitS) t = std::min(t, timeout);
    return t;
}
void Sdmmc::advance(double t) {
    constexpr double Eps = 1e-6;
    const bool moving = dp == Recv || dp == Send || dp == Crc, waiting = dp == WaitR || dp == WaitS;
    if (gap > 0) gap -= t;
    if (gap < Eps) gap = 0;
    if (moving && (left -= t) < Eps) step();
    else if (waiting && (timeout -= t) < Eps) stop(DTIMEOUT);
    if (cmdOn && (cmdLeft -= t) < Eps) finishCommand();
    if (card && card->sending() && gap <= 0 && dp == Off && fresh) {
        fresh = false; warn("-late", "SD 卡開始送出資料時 " + name + " 尚未啟動接收 (DCTRL.DTEN),資料遺失"); card->sendBlock();
    }
    settle();
}
void Sdmmc::tick(u64 n) {
    const double per = cyclesPerClock();
    if (per <= 0) return;
    for (double t = double(n) / per; t > 1e-9;) { const double e = nextEvent(true); if (e >= Forever) return; const double d = std::min(t, std::max(e, 1e-6)); advance(d); t -= d; }
}
u64 Sdmmc::next() {
    const double per = cyclesPerClock(), e = per > 0 ? nextEvent(false) : Forever;
    return e >= Forever ? ~0ull : u64(std::max(1.0, std::ceil(e * per)));
}
