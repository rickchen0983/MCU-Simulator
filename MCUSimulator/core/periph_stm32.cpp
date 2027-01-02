#include "periph_stm32.h"
#include "devices.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace {
constexpr u64 Never = ~0ull;
u32 merge(u32 o, u32 v, u32 m) { return (o & ~m) | (v & m); }
u64 whole(double v) { return v <= 1 ? 1 : u64(std::ceil(v - 1e-9)); }
}

// ================================================================ RCC
namespace {
/// 把 CR 的開關位元複製到緊接的就緒位元
u32 ready(u32 v, std::initializer_list<int> on) { for (int b : on) v = (v & ~(2u << b)) | (v >> b & 1) << (b + 1); return v; }
}
void RccL4::reset() {
    const u32 bd = reg(0x90); const bool warm = m.cycles != 0;
    Periph::reset();
    reg(0) = 0x63; reg(4) = 0x10000040; reg(0x0C) = reg(0x10) = reg(0x14) = 0x1000; reg(0x48) = 0x100; reg(0x94) = 0x0C000600;
    if (warm) reg(0x90) = bd;
    update();
}
double RccL4::msi() {
    static const double f[] = {100e3, 200e3, 400e3, 800e3, 1e6, 2e6, 4e6, 8e6, 16e6, 24e6, 32e6, 48e6};
    const u32 r = reg(0) & 8 ? reg(0) >> 4 & 15 : reg(0x94) >> 8 & 15;
    return f[std::min(r, 11u)];
}
double RccL4::pllIn() { const u32 s = reg(0x0C) & 3; return (s == 1 ? msi() : s == 2 ? 16e6 : 0) / ((reg(0x0C) >> 4 & 7) + 1); }
double RccL4::pllOut(u32 cfg, int f) { return pllIn() * (cfg >> 8 & 127) / (2 * ((cfg >> f & 3) + 1)); }
void RccL4::update() {
    const u32 cr = reg(0); u32 cfgr = reg(8);
    const bool rdy[] = {(cr & 2) != 0, (cr & 1u << 10) != 0, false, (cr & 1u << 25) != 0 && (reg(0x0C) & 1u << 24)};
    const u32 sw = cfgr & 3, use = rdy[sw] ? sw : cfgr >> 2 & 3;
    reg(8) = cfgr = (cfgr & ~0xCu) | use << 2;
    sysclk = use == 0 ? msi() : use == 1 ? 16e6 : pllOut(reg(0x0C), 25);
    source = use == 0 ? "MSI" : use == 1 ? "HSI16" : "PLL";
    if (use == 3 && (pllIn() < 3.99e6 || pllIn() > 16.01e6)) warn("-pllin", "PLL 輸入頻率超出 4~16 MHz");
    setDividers(cfgr >> 4 & 15, cfgr >> 8 & 7, cfgr >> 11 & 7);
}
void RccL4::write(u32 off, u32 val, u32 mask) {
    u32 n = merge(reg(off), val, mask);
    switch (off) {
    case 0x00: {
        static const u32 inUse[] = {1, 1u << 8, 1u << 16, 1u << 24};
        n |= inUse[reg(8) >> 2 & 3];
        if (n & 1u << 16) warn("-hse", "這塊板子沒有焊接 HSE 晶振 (X2),HSERDY 不會成立");
        n = ready(n, {0, 24, 26, 28}) & ~(1u << 17);
        n = (n & ~(1u << 10)) | (n >> 8 & 1) << 10;
        break;
    }
    case 0x0C: if ((reg(0) & 1u << 24) && ((n ^ reg(off)) & 0x7F73)) { warn("-pll", "PLL 開啟時修改了 PLL 設定,真實硬體會忽略這次修改"); n = (n & ~0x7F73u) | (reg(off) & 0x7F73); } break;
    case 0x1C: return;
    case 0x20: n = 0; break;
    case 0x28: case 0x2C: case 0x30: case 0x38: case 0x3C: case 0x40: reg(off) = n; m.peripheralReset(off, n); return;
    case 0x90: n = ready(n, {0}); break;
    case 0x94: n = ready(n, {0}); if (val & mask & 1u << 23) n &= 0x00FFFFFF; else n = (n & 0x00FFFFFF) | (reg(off) & 0xFF000000); break;
    }
    reg(off) = n;
    if (off == 0 || off == 8 || off == 0x0C || off == 0x94) update();
}
double RccL4::kernelClock(const Periph& p) {
    const std::string& n = p.name; const u32 c = reg(0x88);
    auto uart = [&](int sh, int bus) { const u32 s = c >> sh & 3; return s == 0 ? pclk[bus] : s == 1 ? sysclk : s == 2 ? 16e6 : 32768.0; };
    if (n == "USART1") return uart(0, 2);
    if (n == "USART2") return uart(2, 1);
    if (n == "USART3") return uart(4, 1);
    if (n == "UART4") return uart(6, 1);
    if (n == "UART5") return uart(8, 1);
    if (n == "LPUART1") return uart(10, 1);
    if (n.rfind("I2C", 0) == 0) { const u32 s = c >> (12 + 2 * (n[3] - '1')) & 3; return s == 0 ? pclk[1] : s == 1 ? sysclk : 16e6; }
    if (n == "ADC") { const u32 s = c >> 28 & 3; return s == 1 ? pllOut(reg(0x10), 25) : s == 2 ? pllOut(reg(0x14), 25) : sysclk; }
    return pclk[p.gate.bus];
}

void RccF7::reset() {
    const u32 bd = reg(0x70); const bool warm = m.cycles != 0;
    Periph::reset();
    reg(0) = 0x83; reg(4) = 0x24003010; reg(0x30) = 0x00100000; reg(0x74) = 0x0E000000; reg(0x84) = reg(0x88) = 0x24003000;
    if (warm) reg(0x70) = bd;
    update();
}
double RccF7::vcoIn() { const u32 c = reg(4); return (c >> 22 & 1 ? 25e6 : 16e6) / std::max(1u, c & 63); }
void RccF7::update() {
    const u32 cr = reg(0), pll = reg(4); u32 cfgr = reg(8);
    const bool rdy[] = {(cr & 2) != 0, (cr & 1u << 17) != 0, (cr & 1u << 25) != 0, false};
    const u32 sw = cfgr & 3, use = rdy[sw] ? sw : cfgr >> 2 & 3;
    reg(8) = cfgr = (cfgr & ~0xCu) | use << 2;
    sysclk = use == 0 ? 16e6 : use == 1 ? 25e6 : vcoIn() * (pll >> 6 & 511) / (2 * ((pll >> 16 & 3) + 1));
    source = use == 0 ? "HSI" : use == 1 ? "HSE" : "PLL";
    setDividers(cfgr >> 4 & 15, cfgr >> 10 & 7, cfgr >> 13 & 7);
    if (reg(0x8C) >> 24 & 1) for (int b = 1; b < 3; b++) { const u32 p = cfgr >> (b == 1 ? 10 : 13) & 7, d = p < 4 ? 1 : 2u << (p - 4); timDiv[b] = d <= 4 ? 1 : d / 4; }
}
void RccF7::write(u32 off, u32 val, u32 mask) {
    u32 n = merge(reg(off), val, mask);
    switch (off) {
    case 0x00: { static const u32 inUse[] = {1, 1u << 16, 1u << 24, 0}; n |= inUse[reg(8) >> 2 & 3]; n = ready(n, {0, 16, 24, 26, 28}); break; }
    case 0x04: if ((reg(0) & 1u << 24) && ((n ^ reg(4)) & 0x437FFF)) { warn("-pll", "PLL 開啟時修改了 PLL 設定,真實硬體會忽略這次修改"); n = (n & ~0x437FFFu) | (reg(4) & 0x437FFF); } break;
    case 0x0C: n &= 0x0000FF00; break;
    case 0x10: case 0x14: case 0x18: case 0x20: case 0x24: reg(off) = n; m.peripheralReset(off, n); return;
    case 0x70: n = ready(n, {0}); break;
    case 0x74: n = ready(n, {0}); if (val & mask & 1u << 24) n &= 0x00FFFFFF; else n = (n & 0x00FFFFFF) | (reg(off) & 0xFF000000); break;
    }
    reg(off) = n;
    if (off == 0 || off == 4 || off == 8 || off == 0x8C) update();
}
double RccF7::kernelClock(const Periph& p) {
    const std::string& n = p.name; const u32 c = reg(0x90);
    if (n.find("ART") != std::string::npos) {
        const u32 s = c >> 2 * (n.back() - '1') & 3;
        return s == 0 ? pclk[p.gate.bus] : s == 1 ? sysclk : s == 2 ? 16e6 : 32768.0;
    }
    if (n.rfind("I2C", 0) == 0) { const u32 s = c >> (16 + 2 * (n[3] - '1')) & 3; return s == 0 ? pclk[1] : s == 1 ? sysclk : 16e6; }
    if (n == "ADC") return pclk[2];
    if (n == "SDMMC1") {                                            // SYSCLK,或來自 PLL Q / PLLSAI P 的 48 MHz
        const u32 q = reg(4) >> 24 & 15, s = reg(0x88);
        if (c >> 28 & 1) return sysclk;
        if (c >> 27 & 1) return reg(0) >> 28 & 1 ? vcoIn() * (s >> 6 & 511) / (2 * ((s >> 16 & 3) + 1)) : 0;
        return (reg(0) >> 25 & 1) && q ? vcoIn() * (reg(4) >> 6 & 511) / q : 0;
    }
    if (n == "LTDC") { const u32 s = reg(0x88); return (reg(0) >> 28 & 1) && (s >> 28 & 7) ? vcoIn() * (s >> 6 & 511) / (s >> 28 & 7) / (2u << (reg(0x8C) >> 16 & 3)) : 0; }
    return pclk[p.gate.bus];
}

// ================================================================ FLASH
void FlashL4::reset() { Periph::reset(); reg(0) = 0x600; reg(0x14) = 0xC0000000; reg(0x20) = 0xFFEFF8AA; key = optKey = 0; firstOff = ~0u; }
void FlashL4::error(u32 bit, const std::string& why) { reg(0x10) |= 1u << bit | (reg(0x14) >> 25 & 1) << 1; m.log("flash" + std::to_string(bit), why); }
void FlashL4::program(u32 a, u32 off, int size, u32 val) {
    if (reg(0x14) >> 31 || !(reg(0x14) & (1 | 1u << 18))) { error(7, "寫入 Flash 0x" + hex8(a) + ",但 Flash 未解鎖或未設定 PG (PGSERR)"); return; }
    if (size != 4) { error(6, "STM32L4 的 Flash 只能以 32 位元存取寫入 64 位元資料 (SIZERR)"); return; }
    if (!(off & 4)) { first = val; firstOff = off; return; }
    if (firstOff + 4 != off) { error(5, "Flash 的 64 位元寫入未對齊 (PGAERR)"); return; }
    u8* p = &m.flash.data[off - 4];
    firstOff = ~0u;
    const bool blank = std::all_of(p, p + 8, [](u8 b) { return b == 0xFF; });
    if (!blank && (first || val)) { error(3, "寫入未抹除的 Flash 0x" + hex8(a - 4) + " (PROGERR)"); return; }
    std::memcpy(p, &first, 4); std::memcpy(p + 4, &val, 4);
    if (reg(0x14) >> 24 & 1) reg(0x10) |= 1;
}
void FlashL4::write(u32 off, u32 val, u32 mask) {
    u32& cr = reg(0x14);
    switch (off) {
    case 0x00: reg(0) = merge(reg(0), val, mask); m.clockChanged(); break;
    case 0x08: if (key == 0 && val == 0x45670123) key = 1; else if (key == 1 && val == 0xCDEF89AB) { cr &= ~(1u << 31); key = 0; } else key = -1; break;
    case 0x0C: if (optKey == 0 && val == 0x08192A3B) optKey = 1; else if (optKey == 1 && val == 0x4C5D6E7F) { cr &= ~(1u << 30); optKey = 0; } else optKey = -1; break;
    case 0x10: reg(0x10) &= ~(val & mask); break;
    case 0x14: {
        if (cr >> 31) break;
        const u32 n = merge(cr, val, mask);
        if (val & mask & 1u << 16) {
            const u32 half = m.flash.size() / 2;
            if (n & 2) m.eraseFlash(m.flash.base + (n >> 11 & 1) * half + (n >> 3 & 255) * 2048, 2048);
            if (n & 4) m.eraseFlash(m.flash.base, half);
            if (n & 1u << 15) m.eraseFlash(m.flash.base + half, half);
            if (n >> 24 & 1) reg(0x10) |= 1;
        }
        if (val & mask & 1u << 17) warn("-opt", "Option bytes 的變更只保留在暫存器,不會改變開機行為");
        if (val & mask & 1u << 27) m.requestReset("OBL", 25, "重新載入 option bytes");
        cr = (n & ~(1u << 16 | 1u << 17 | 1u << 27)) | (n >> 31 << 31) | (cr & 1u << 30);
        break;
    }
    case 0x04: break;
    default: if (!(cr >> 30 & 1)) Periph::write(off, val, mask);
    }
}
void FlashF7::reset() { Periph::reset(); reg(0x10) = 1u << 31; reg(0x14) = 0xC0FFAAFD; reg(0x18) = 0x00400080; key = optKey = 0; }
void FlashF7::program(u32 a, u32 off, int size, u32 val) {
    if (reg(0x10) >> 31 || !(reg(0x10) & 1)) { reg(0xC) |= 0x80; m.log("flash-pg", "寫入 Flash 0x" + hex8(a) + ",但 Flash 未解鎖或未設定 PG (ERSERR)"); return; }
    if (size != std::min(4, 1 << (reg(0x10) >> 8 & 3))) { reg(0xC) |= 0x40; m.log("flash-size", "Flash 寫入寬度與 PSIZE 不符 (PGPERR)"); return; }
    for (int i = 0; i < size; i++) m.flash.data[off + u32(i)] &= u8(val >> i * 8);       // F7 只能把 1 寫成 0,不檢查是否已抹除
    if (reg(0x10) >> 24 & 1) reg(0xC) |= 1;
}
void FlashF7::write(u32 off, u32 val, u32 mask) {
    u32& cr = reg(0x10);
    switch (off) {
    case 0x00: reg(0) = merge(reg(0), val, mask); m.clockChanged(); break;
    case 0x04: if (key == 0 && val == 0x45670123) key = 1; else if (key == 1 && val == 0xCDEF89AB) { cr &= ~(1u << 31); key = 0; } else key = -1; break;
    case 0x08: if (optKey == 0 && val == 0x08192A3B) optKey = 1; else if (optKey == 1 && val == 0x4C5D6E7F) { reg(0x14) &= ~1u; optKey = 0; } else optKey = -1; break;
    case 0x0C: reg(0xC) &= ~(val & mask); break;
    case 0x10: {
        if (cr >> 31) break;
        const u32 n = merge(cr, val, mask);
        if (val & mask & 1u << 16) {
            const u32 s = n >> 3 & 15;
            if (n & 4) m.eraseFlash(m.flash.base, m.flash.size());
            else if (n & 2) m.eraseFlash(m.flash.base + (s < 4 ? s * 0x8000 : s == 4 ? 0x20000 : (s - 4) * 0x40000), s < 4 ? 0x8000 : s == 4 ? 0x20000 : 0x40000);
            if (n >> 24 & 1) reg(0xC) |= 1;
        }
        cr = n & ~(1u << 16);
        break;
    }
    case 0x14: if (!(reg(0x14) & 1)) { if (val & 2) warn("-opt", "Option bytes 的變更只保留在暫存器,不會改變開機行為"); reg(0x14) = val & ~2u; } break;
    case 0x18: if (!(reg(0x14) & 1)) reg(0x18) = val; break;
    }
}

// ================================================================ DMA
void DmaCtl::reset() { Periph::reset(); ch = {}; csel = 0; }
u32 DmaCtl::flagBits(int i, u32 f) const {                          // f:1=TC 2=HT 4=TE
    if (fam == Family::L4) return (f ? 1u : 0) << i * 4 | (f & 1) << (i * 4 + 1) | (f >> 1 & 1) << (i * 4 + 2) | (f >> 2 & 1) << (i * 4 + 3);
    static const int sh[] = {0, 6, 16, 22};
    return ((f & 1) << 5 | (f & 2) << 3 | (f >> 2 & 1) << 3) << sh[i & 3];
}
u32 DmaCtl::read(u32 off, bool) {
    if (fam == Family::L4) {
        if (off == 0) { u32 v = 0; for (int i = 0; i < 7; i++) v |= flagBits(i, ch[size_t(i)].flags); return v; }
        if (off == 0xA8) return csel;
        const u32 i = (off - 8) / 20;
        if (off < 8 || i >= 7) return 0;
        const Ch& c = ch[i];
        switch ((off - 8) % 20) { case 0: return c.cr; case 4: return c.ndtr; case 8: return c.par; case 12: return c.mar; }
        return 0;
    }
    if (off < 8) { u32 v = 0; for (int i = 0; i < 4; i++) v |= flagBits(i, ch[off + size_t(i)].flags); return v; }
    const u32 i = (off - 0x10) / 24;
    if (off < 0x10 || i >= 8) return 0;
    const Ch& c = ch[i];
    switch ((off - 0x10) % 24) { case 0: return c.cr; case 4: return c.ndtr; case 8: return c.par; case 12: return c.mar; case 16: return c.mar1; default: return c.fcr; }
}
void DmaCtl::write(u32 off, u32 val, u32 mask) {
    u32 i, k;
    if (fam == Family::L4) {
        if (off == 4) {
            for (int j = 0; j < 7; j++) { const u32 b = val >> j * 4 & 15; Ch& c = ch[size_t(j)]; if (b & 1) c.flags = 0; c.flags &= ~((b >> 1 & 1) | (b >> 1 & 2) | (b >> 1 & 4)); }
            return;
        }
        if (off == 0xA8) { csel = merge(csel, val, mask); for (int j = 0; j < 7; j++) resolve(j); return; }
        if (off < 8) return;
        i = (off - 8) / 20; k = (off - 8) % 20;
    } else {
        if (off == 8 || off == 12) {
            static const int sh[] = {0, 6, 16, 22};
            for (size_t j = 0; j < 4; j++) { const u32 b = val >> sh[j]; ch[(off - 8) + j].flags &= ~((b >> 5 & 1) | (b >> 3 & 2) | (b >> 1 & 4)); }
            return;
        }
        if (off < 0x10) return;
        i = (off - 0x10) / 24; k = (off - 0x10) % 24;
    }
    if (i >= u32(count())) return;
    Ch& c = ch[i];
    if (k == 0) {
        const bool was = c.cr & 1;
        c.cr = merge(c.cr, val, mask);
        if (!was && (c.cr & 1)) start(int(i));
        if (was && !(c.cr & 1)) { c.on = false; c.left = 0; }
        return;
    }
    if (k == 16 && fam == Family::F7) { c.mar1 = val; return; }
    if (k == 20) { c.fcr = val; return; }
    if (k == 12 && fam == Family::F7 && (c.cr & 1) && (c.cr >> 18 & 1)) { c.mar = val; return; }    // 雙緩衝模式可更新未使用的位址
    if (c.cr & 1) { warn("-en" + std::to_string(i), name + " 通道啟用中修改設定暫存器,真實硬體會忽略"); return; }
    if (k == 4) c.ndtr = val & 0xFFFF; else if (k == 8) c.par = val; else if (k == 12) c.mar = val;
}
void DmaCtl::resolve(int i) {
    Ch& c = ch[size_t(i)];
    const u32 req = fam == Family::L4 ? csel >> i * 4 & 15 : c.cr >> 25 & 7;
    const int id = fam == Family::L4 ? i + 1 : i;
    c.src.clear();
    for (const auto& q : requests) if (q.ctrl == index && q.ch == id && q.req == req) if (Periph* p = lookup(q.periph)) c.src.push_back({p, q.signal});
}
void DmaCtl::start(int i) {
    Ch& c = ch[size_t(i)];
    resolve(i); active = true;
    if (flowed(c)) c.ndtr = 0xFFFF;                                 // 長度由周邊決定,硬體固定為 0xFFFF
    c.count = c.ndtr; c.done = 0; c.on = c.ndtr != 0; c.half = false; c.left = 0;
    if (!c.on) return;
    if (m2m(c)) c.left = 4ull * c.ndtr + 8;
    else if (c.src.empty()) warn("-src" + std::to_string(i), name + (fam == Family::L4 ? " 通道 " + std::to_string(i + 1) : " Stream " + std::to_string(i)) + " 選擇的請求來源尚未模擬,傳輸不會進行");
}
void DmaCtl::item(Ch& c, u32 n) {
    u32 ps, ms, src, dst, ss, ds; bool toPeriph, pinc, minc;
    if (fam == Family::L4) { toPeriph = c.cr >> 4 & 1; pinc = c.cr >> 6 & 1; minc = c.cr >> 7 & 1; ps = c.cr >> 8 & 3; ms = c.cr >> 10 & 3; }
    else { toPeriph = (c.cr >> 6 & 3) == 1; pinc = c.cr >> 9 & 1; minc = c.cr >> 10 & 1; ps = ms = c.cr >> 11 & 3; }   // FIFO 打包後等同以周邊寬度連續存取記憶體
    const u32 mem = fam == Family::F7 && (c.cr >> 18 & 1) && (c.cr >> 19 & 1) ? c.mar1 : c.mar;
    const u32 p = c.par + (pinc ? n << ps : 0), a = mem + (minc ? n << ms : 0);
    if (toPeriph) { src = a; ss = ms; dst = p; ds = ps; } else { src = p; ss = ps; dst = a; ds = ms; }
    m.busWrite(dst, 1 << ds, m.busRead(src, 1 << ss));
}
void DmaCtl::finish(Ch& c) {
    c.flags |= 1;
    const bool dbm = fam == Family::F7 && (c.cr >> 18 & 1), circ = (fam == Family::L4 ? c.cr >> 5 & 1 : c.cr >> 8 & 1) || dbm;
    if (circ) { c.ndtr = c.count; c.done = 0; c.half = false; if (dbm) c.cr ^= 1u << 19; }
    else { c.on = false; if (fam == Family::F7) c.cr &= ~1u; }
}
void DmaCtl::fail(int i, const Fault& e) {
    Ch& c = ch[size_t(i)];
    c.flags |= 4; c.cr &= ~1u; c.on = false; c.left = 0;
    m.log(name + "-te" + std::to_string(i), name + " 傳輸錯誤:" + e.reason, true);
}
void DmaCtl::pump() {
    active = false;
    for (int i = 0; i < count(); i++) {
        Ch& c = ch[size_t(i)];
        if (!c.on || c.src.empty() || m2m(c)) continue;
        active = true;
        try {
            for (int guard = 0; c.on && guard < 65536; guard++) {
                const auto it = std::find_if(c.src.begin(), c.src.end(), [](const auto& s) { return s.first->dmaReq(s.second); });
                if (it == c.src.end()) break;
                it->first->dmaAck(it->second);
                m.mark(it->first); m.mark(this);
                item(c, c.done++);
                if (flowed(c)) { c.ndtr--; if (it->first->dmaEnd(it->second)) finish(c); if (m.tracing()) m.tracePins(); continue; }
                c.ndtr--;
                if (!c.half && c.ndtr <= c.count / 2) { c.half = true; c.flags |= 2; }
                if (!c.ndtr) finish(c);
                if (m.tracing()) m.tracePins();
            }
        } catch (const Fault& e) { fail(i, e); }
    }
}
void DmaCtl::tick(u64 n) {
    for (int i = 0; i < count(); i++) {
        Ch& c = ch[size_t(i)];
        if (!c.left) continue;
        if (n < c.left) { c.left -= n; continue; }
        c.left = 0;
        try { for (u32 k = 0; k < c.count; k++) item(c, k); c.ndtr = 0; c.flags |= 2; finish(c); } catch (const Fault& e) { fail(i, e); }
    }
}
u64 DmaCtl::next() { u64 d = Never; for (const Ch& c : ch) if (c.left) d = std::min(d, c.left); return d; }
void DmaCtl::irq(Irqs& q) {
    for (int i = 0; i < count(); i++) {
        const Ch& c = ch[size_t(i)];
        if (!c.flags) continue;
        const u32 en = fam == Family::L4 ? c.cr >> 1 & 7 : (c.cr >> 4 & 1) | (c.cr >> 2 & 2) | (c.cr & 4);
        if (c.flags & en) q.set(irqs[size_t(i)]);
    }
}

// ================================================================ SPI
void Spi::reset() { Periph::reset(); reg(4) = 0x700; reg(0x10) = 7; txf.clear(); rxf.clear(); f = {}; ovr = false; held = 0; }
u32 Spi::sr() {
    auto lvl = [](size_t n) { return u32(n >= 3 ? 3 : n); };
    const size_t need = reg(4) >> 12 & 1 ? 1 : 2;
    return (rxf.size() >= need ? 1 : 0) | (txf.size() <= 2 ? 2 : 0) | (ovr ? 0x40 : 0) | (f.on || (!txf.empty() && (cr1() & 0x40)) ? 0x80 : 0) | lvl(rxf.size()) << 9 | lvl(txf.size()) << 11;
}
u32 Spi::read(u32 off, bool peek) {
    if (off == 8) { const u32 v = sr(); if (!peek && rxf.empty()) ovr = false; return v; }
    if (off != 12) return reg(off);
    const size_t n = m.accessSize == 1 ? 1 : 2; u32 v = 0;
    for (size_t i = 0; i < n && i < rxf.size(); i++) v |= u32(rxf[i]) << i * 8;
    if (!peek) for (size_t i = 0; i < n && !rxf.empty(); i++) rxf.pop_front();
    return v;
}
void Spi::write(u32 off, u32 val, u32 mask) {
    if (off == 8) return;
    if (off == 12) {
        const size_t n = m.accessSize == 1 ? 1 : 2;
        if (txf.size() + n > 4) { warn("-full", name + " 的傳送 FIFO 已滿仍寫入 DR,資料遺失"); return; }
        for (size_t i = 0; i < n; i++) txf.push_back(u8(val >> i * 8));
    } else {
        Periph::write(off, val, mask);
        if (off == 0 && (val & 0x2000)) warn("-crc", name + " 的硬體 CRC 尚未支援");
        if (off == 0x1C && (val & 0x800)) warn("-i2s", name + " 的 I2S 模式尚未支援");
    }
    if (!f.on) begin(m.cycles);
}
/// 開始下一個框架;沒有可送的資料時回傳 false
bool Spi::begin(u64 cyc) {
    const u32 c = cr1();
    if (!(c & 0x40)) return false;
    if (!(c & 4)) { if (!txf.empty()) warn("-slave", name + " 的從模式尚未支援(沒有外部主裝置提供時脈)"); return false; }
    const bool bidi = c >> 15 & 1, rxOnly = bidi ? !(c >> 14 & 1) : c >> 10 & 1;
    const int b = bits(); const size_t need = b > 8 ? 2 : 1;
    if (!rxOnly && txf.size() < need) return false;
    u32 tx = 0;
    if (!rxOnly) for (size_t i = 0; i < need; i++) { tx |= u32(txf.front()) << i * 8; txf.pop_front(); }
    const u32 msk = (1u << b) - 1;
    auto rev = [&](u32 v) { u32 o = 0; for (int i = 0; i < b; i++) if (v >> i & 1) o |= 1u << (b - 1 - i); return o; };
    tx &= msk;
    u32 wire = c & 0x80 ? rev(tx) : tx, rx = msk; bool drive = false;
    for (auto& d : m.spiDevices) if (d->bus == this && d->selected) { rx &= d->transfer(rxOnly ? msk : wire, b); drive = true; }
    if (!drive) { rx = 0; for (const auto& p : m.pinFunctions) if (p.periph == this && p.signal == 1 && m.function(p.port, p.pin) == &p && m.gpio[size_t(p.port)]->ext[size_t(p.pin)] == Level::High) rx = msk; }
    f.on = true; f.rxOnly = rxOnly; f.txOnly = bidi && !rxOnly; f.drive = drive; f.tx = wire; f.rx = rx & msk; f.bits = b;
    f.half = m.rcc->hclk / m.rcc->pclk[gate.bus] * (1 << (c >> 3 & 7));
    f.total = f.left = whole(f.half * 2 * b);
    if (!m.routed(this, 2)) warn("-sck", name + " 正在傳輸,但沒有腳位設為 SCK 複用功能");
    if (m.tracing()) for (int s = 0; s < 3; s++) m.traceSignal(this, s, output(s), cyc);
    return true;
}
Level Spi::at(int s, int h) {
    const bool cpol = cr1() & 2, cpha = cr1() & 1;
    if (s == 2) return (h >= 2 * f.bits ? cpol : ((h & 1) != 0) != cpha ? !cpol : cpol) ? Level::High : Level::Low;
    if (s == 0 && f.rxOnly && (cr1() >> 15 & 1)) { if (!f.drive) return Level::Z; }         // 單線接收:由從裝置驅動同一條線
    else if (s == 0 && f.rxOnly) return held ? Level::High : Level::Low;
    if (s == 1 && !f.drive) return Level::Z;
    const int k = std::min(h / 2, f.bits - 1);
    return (((s == 0 && !f.rxOnly) ? f.tx : f.rx) >> (f.bits - 1 - k) & 1) ? Level::High : Level::Low;
}
Level Spi::output(int s) {
    if (!(cr1() & 0x40) && !f.on) return s == 2 && !(cr1() & 4) ? Level::Z : s == 2 ? (cr1() & 2 ? Level::High : Level::Low) : Level::Z;
    if (s == 3) return !(reg(4) & 4) ? Level::Z : f.on || !(reg(4) & 8) ? Level::Low : Level::High;
    if (f.on) return at(s, int((double(f.total - f.left) + 0.5) / f.half));
    return s == 2 ? (cr1() & 2 ? Level::High : Level::Low) : s == 0 ? (held ? Level::High : Level::Low) : Level::Z;
}
void Spi::emitEdges(u64 from, u64 to, u64 cyc) {
    if (!m.tracing()) return;
    for (int h = std::max(1, int(double(from) / f.half)); h <= 2 * f.bits; h++) {
        const u64 t = u64(std::llround(h * f.half));
        if (t > to) break;
        if (t > from) for (int s = 0; s < 3; s++) m.traceSignal(this, s, at(s, h), cyc + t - from);
    }
}
void Spi::tick(u64 n) {
    const u64 start = m.syncedAt - n; u64 t = n;
    while (f.on && t >= f.left) {
        emitEdges(f.total - f.left, f.total, start + n - t);
        t -= f.left; f.on = false; held = f.rxOnly ? held : f.tx & 1;
        if (!f.txOnly) {
            u32 v = f.rx; const size_t k = f.bits > 8 ? 2 : 1;
            if (cr1() & 0x80) { u32 o = 0; for (int i = 0; i < f.bits; i++) if (v >> i & 1) o |= 1u << (f.bits - 1 - i); v = o; }
            if (rxf.size() + k > 4) { if (!ovr) warn("-ovr", name + " 接收溢位 (OVR)"); ovr = true; }
            else for (size_t i = 0; i < k; i++) rxf.push_back(u8(v >> i * 8));
        }
        if (!begin(start + n - t) && !(cr1() & 0x40)) break;
    }
    if (f.on) { const u64 e = f.total - f.left; emitEdges(e, e + t, start + n - t); f.left -= t; }
}

// ================================================================ I2C(主模式)
void I2c::clear() { isr = 1; seg = Seg::None; left = total = 0; q = 0; waitTx = waitRx = txValid = false; dev = nullptr; line[0] = line[1] = Level::High; }
u32 I2c::read(u32 off, bool peek) {
    if (off == 0x18) return isr;
    if (off == 0x24) { if (!peek) { isr &= ~4u; if (waitRx) { waitRx = false; advance(m.cycles); } } return rxd; }
    return off == 0x1C ? 0 : reg(off);
}
void I2c::set(int s, bool v, u64 cyc) { const Level l = v ? Level::High : Level::Low; if (line[s] == l) return; line[s] = l; if (m.tracing()) m.traceSignal(this, s, l, cyc); }
void I2c::begin(Seg s, u64 cyc) {
    const u32 t = reg(0x10);
    const double ratio = m.rcc->hclk / m.rcc->kernelClock(*this);
    quarter = whole(((t >> 28) + 1.0) * ((t & 0xFF) + (t >> 8 & 0xFF) + 2) * ratio / 4);
    seg = s; q = 0; left = quarter;
    if (s == Seg::Tx || s == Seg::Addr || s == Seg::Rx) total = 36; else total = 4;
    step(cyc);
}
/// 每四分之一個 SCL 週期更新線路;SDA 在 SCL 拉低後才改變
void I2c::step(u64 cyc) {
    if (seg == Seg::Start) { if (q == 0) set(1, true, cyc); else if (q == 1) set(0, true, cyc); else if (q == 2) set(1, false, cyc); else set(0, false, cyc); return; }
    if (seg == Seg::Stop) { if (q == 0) set(0, false, cyc); else if (q == 1) set(1, false, cyc); else if (q == 2) set(0, true, cyc); else set(1, true, cyc); return; }
    const int bit = q / 4;
    switch (q & 3) {
    case 0: set(0, false, cyc); break;
    case 1: set(1, bit < 8 ? shift >> (7 - bit) & 1 : shift >> 8 & 1, cyc); break;   // 第 9 位元 = ACK (0)
    case 2: set(0, true, cyc); break;
    }
}
void I2c::tick(u64 n) {
    const u64 start = m.syncedAt - n; u64 t = n;
    while (seg != Seg::None && t >= left) {
        t -= left;
        if (u64(++q) < total) { left = quarter; step(start + n - t); } else { const Seg was = seg; done(start + n - t); if (seg == was && seg == Seg::None) break; }
    }
    if (seg != Seg::None) left -= t;
}
void I2c::done(u64 cyc) {
    const Seg s = seg;
    seg = Seg::None;
    if (s != Seg::Start && s != Seg::Stop) set(0, false, cyc);
    switch (s) {
    case Seg::Start: {
        const u32 addr = reg(4) & 0xFE;
        dev = nullptr;
        for (auto& d : m.i2cDevices) if (d.bus == this && d.dev->address == int(addr)) dev = d.dev.get();
        if (reg(4) >> 11 & 1) warn("-10b", name + " 的 10 位元位址尚未支援");
        if (!m.routed(this, 0) || !m.routed(this, 1)) { dev = nullptr; warn("-pin", name + " 正在傳輸,但 SCL / SDA 沒有設為複用功能"); }
        reading = reg(4) >> 10 & 1; shift = addr | (reading ? 1 : 0) | (dev ? 0 : 256);
        begin(Seg::Addr, cyc);
        break;
    }
    case Seg::Addr:
        if (!dev) { isr |= 0x10; txValid = false; begin(Seg::Stop, cyc); break; }
        dev->start(reading); count = reg(4) >> 16 & 255;
        advance(cyc);
        break;
    case Seg::Tx: {
        count--;
        if (shift >> 8 & 1) { isr = (isr & ~2u) | 0x10; begin(Seg::Stop, cyc); break; }
        advance(cyc);
        break;
    }
    case Seg::Rx: rxd = shift & 255; isr |= 4; count--; advance(cyc); break;
    case Seg::Stop: isr = (isr & ~(1u << 15 | 2u)) | 0x20; reg(4) &= ~(1u << 14); dev = nullptr; break;
    case Seg::None: break;
    }
}
void I2c::advance(u64 cyc) {
    if (!count) {
        if (reg(4) >> 24 & 1) isr |= 0x80;                           // RELOAD:等待新的 NBYTES
        else if (reg(4) >> 25 & 1) begin(Seg::Stop, cyc);
        else isr |= 0x40;
        return;
    }
    if (reading) {
        if (isr & 4) { waitRx = true; return; }                      // RXDR 尚未讀取:拉住 SCL
        shift = dev->read() | (count == 1 && !(reg(4) >> 24 & 1) ? 256u : 0);
        begin(Seg::Rx, cyc);
    } else if (txValid) {
        txValid = false; isr |= 1;
        const bool ack = dev->write(u8(txd));
        shift = (txd & 255) | (ack ? 0 : 256);
        if (count > 1) isr |= 2;
        begin(Seg::Tx, cyc);
    } else { waitTx = true; isr |= 2; }
}
void I2c::write(u32 off, u32 val, u32 mask) {
    if (off == 0x18) { if (val & 1) { isr |= 1; txValid = false; } return; }
    if (off == 0x1C) { isr &= ~(val & 0x3F38); return; }
    if (off == 0x24) return;
    if (off == 0x28) {
        txd = val & 255; txValid = true; isr &= ~3u;
        if (waitTx) { waitTx = false; advance(m.cycles); }
        return;
    }
    const u32 old = reg(off);
    Periph::write(off, val, mask);
    if (off == 0 && !(reg(0) & 1)) { clear(); return; }
    if (off != 4 || !(reg(0) & 1)) { if (off == 4) reg(4) = old; return; }
    if ((isr & 0x80) && (val >> 16 & 255)) { isr &= ~0x80u; count = val >> 16 & 255; if (!(val & 1u << 13)) advance(m.cycles); }
    if (val & 1u << 13) { reg(4) &= ~(1u << 13); if (seg == Seg::None) { isr = (isr & ~0xC0u) | 1u << 15; waitTx = waitRx = false; begin(Seg::Start, m.cycles); } }
    else if ((val & 1u << 14) && seg == Seg::None && (isr & 1u << 15)) { isr &= ~0xC0u; waitTx = waitRx = false; begin(Seg::Stop, m.cycles); }
}
void I2c::irq(Irqs& q_) {
    const u32 c = reg(0);
    if (isr & c & 0x3E || ((c & 0x40) && (isr & 0xC0))) q_.set(ev);
    if ((c & 0x80) && (isr & 0x3F00)) q_.set(er);
}

// ================================================================ ADC
void AdcBlock::reset() {
    Periph::reset(); u = {};
    if (fam == Family::L4) for (int n = 0; n < 3; n++) { r(n, 8) = 0x20000000; r(n, 0xC) = 0x80000000; } else for (int n = 0; n < 3; n++) r(n, 0x24) = 0xFFF;
}
bool AdcBlock::clocked(int n) { return fam == Family::L4 || n == 3 || (m.rcc->reg(0x44) >> (8 + n) & 1); }
int AdcBlock::length(int n) { return fam == Family::L4 ? int(r(n, 0x30) & 15) + 1 : r(n, 4) >> 8 & 1 ? int(r(n, 0x2C) >> 20 & 15) + 1 : 1; }
int AdcBlock::channel(int n) {
    const int k = u[size_t(n)].rank;
    if (fam == Family::L4) { const int i = k + 1; return int(r(n, 0x30 + u32(i / 5) * 4) >> (i % 5) * 6 & 31); }
    return int(r(n, 0x34 - u32(k / 6) * 4) >> (k % 6) * 5 & 31);
}
u32 AdcBlock::read(u32 off, bool peek) {
    const int n = int(off >> 8);
    if (n == 3) {
        if (off == 0x300 && fam == Family::F7) { u32 v = 0; for (int k = 0; k < 3; k++) v |= (r(k, 0) & 0x3F) << k * 8; return v; }
        return reg(off);
    }
    if (!clocked(n)) { warn("-clk", "ADC" + std::to_string(n + 1) + " 的時脈尚未開啟就被存取"); return 0; }
    const u32 o = off & 255;
    if (o == (fam == Family::L4 ? 0x40u : 0x4Cu)) { if (!peek) r(n, 0) &= fam == Family::L4 ? ~4u : ~2u; return u[size_t(n)].dr; }
    return reg(off);
}
void AdcBlock::write(u32 off, u32 val, u32 mask) {
    const int n = int(off >> 8); const u32 o = off & 255;
    if (n == 3) { Periph::write(off, val, mask); return; }
    if (!clocked(n)) { warn("-clk", "ADC" + std::to_string(n + 1) + " 的時脈尚未開啟就被存取"); return; }
    Unit& a = u[size_t(n)];
    val &= mask;
    if (fam == Family::L4) {
        if (o == 0) { r(n, 0) &= ~val; return; }
        if (o != 8) { Periph::write(off, val, mask); if (o == 0x4C && val) warn("-inj", "ADC 的注入轉換尚未支援"); return; }
        u32& cr = r(n, 8);
        cr = (cr & 0x2F) | (val & 0x70000000);
        if (val & 1) { if (cr >> 29 & 1 || !(cr >> 28 & 1)) warn("-reg", "ADC 仍在深度省電或穩壓器未開啟就設定 ADEN"); cr |= 1; r(n, 0) |= 1; }
        if ((val & 2) && !(cr & 4)) cr &= ~1u;
        if (val & 16) { cr &= ~4u; a.busy = a.armed = false; }
        if (val & 8) warn("-inj", "ADC 的注入轉換尚未支援");
        if ((val & 4) && !(cr & 4)) {
            if (!(cr & 1)) { warn("-en", "ADC 尚未啟用 (ADEN=0) 就啟動轉換"); return; }
            cr |= 4;
            if (r(n, 0xC) >> 10 & 3) a.armed = true; else start(n);
        }
        return;
    }
    if (o == 0) { r(n, 0) &= val | ~mask; return; }
    Periph::write(off, val, mask);
    if (o != 8) return;
    u32& cr2 = r(n, 8);
    if (!(cr2 & 1)) { a.busy = a.armed = false; cr2 &= ~(1u << 30); return; }
    a.armed = cr2 >> 28 & 3;
    if (val & 1u << 22) warn("-inj", "ADC 的注入轉換尚未支援");
    if (val & 1u << 30) { cr2 &= ~(1u << 30); start(n); }
}
void AdcBlock::start(int n) { m.mark(this); Unit& a = u[size_t(n)]; if (a.busy) return; a.busy = true; a.rank = 0; if (fam == Family::F7) r(n, 0) |= 0x10; arm(n); }
void AdcBlock::arm(int n) {
    Unit& a = u[size_t(n)]; const int c = channel(n); double t, clk;
    if (fam == Family::L4) {
        static const double smp[] = {2.5, 6.5, 12.5, 24.5, 47.5, 92.5, 247.5, 640.5}, pre[] = {1, 2, 4, 6, 8, 10, 12, 16, 32, 64, 128, 256};
        const u32 ccr = reg(0x308), mode = ccr >> 16 & 3;
        clk = mode ? double(m.rcc->hclk) / (1 << (mode - 1)) : m.rcc->kernelClock(*this) / pre[std::min(11u, ccr >> 18 & 15)];
        t = smp[r(n, c < 10 ? 0x14 : 0x18) >> (c % 10) * 3 & 7] + 12.5 - 2 * (r(n, 0xC) >> 3 & 3);
        if (r(n, 0x10) & 1) t *= 2 << (r(n, 0x10) >> 2 & 7);
    } else {
        static const double smp[] = {3, 15, 28, 56, 84, 112, 144, 480};
        clk = m.rcc->pclk[2] / (2 * ((reg(0x304) >> 16 & 3) + 1));
        t = smp[r(n, c < 10 ? 0x10 : 0x0C) >> (c % 10) * 3 & 7] + 12 - 2 * (r(n, 4) >> 24 & 3);
    }
    a.left = whole(t * m.rcc->hclk / clk);
}
void AdcBlock::finish(int n) {
    Unit& a = u[size_t(n)]; const int c = channel(n); const bool l4 = fam == Family::L4;
    for (const auto& i : m.analogInputs) for (auto [x, k] : i.channels)
        if (x == n + 1 && k == c && m.gpio[size_t(i.port)]->mode(i.pin) != 3) warn("-pin" + i.name, "ADC" + std::to_string(n + 1) + " 轉換 " + i.name + ",但該腳位未設為類比模式");
    u32 v = m.analog(n + 1, c);
    const u32 res = l4 ? r(n, 0xC) >> 3 & 3 : r(n, 4) >> 24 & 3;
    if (l4 && (r(n, 0x10) & 1)) v = (v * (2u << (r(n, 0x10) >> 2 & 7)) >> (r(n, 0x10) >> 5 & 15)) & 0xFFFF; else v >>= res * 2;
    if (l4 ? r(n, 0xC) >> 5 & 1 : r(n, 8) >> 11 & 1) v = res == 3 ? v << 2 : v << (4 + res * 2);
    const u32 eoc = l4 ? 4 : 2; const bool dma = l4 ? r(n, 0xC) & 1 : r(n, 8) >> 8 & 1;
    const bool last = ++a.rank >= length(n), cont = l4 ? r(n, 0xC) >> 13 & 1 : r(n, 8) >> 1 & 1;
    if ((r(n, 0) & eoc) && !dma && (l4 || (r(n, 8) >> 10 & 1))) r(n, 0) |= l4 ? 0x10 : 0x20;
    a.dr = v;
    if (l4 || last || (r(n, 8) >> 10 & 1) || dma) r(n, 0) |= eoc;
    if (dma) a.dreq = true;
    if (!last) { arm(n); return; }
    if (l4) r(n, 0) |= 8;
    if (cont) { a.rank = 0; arm(n); return; }
    a.busy = false;
    if (l4 && !(r(n, 0xC) >> 10 & 3)) r(n, 8) &= ~4u;
}
void AdcBlock::tick(u64 n) {
    for (int k = 0; k < 3; k++) {
        Unit& a = u[size_t(k)]; u64 t = n;
        while (a.busy && t >= a.left) { t -= a.left; finish(k); if (a.dreq) for (Dma* d : m.dmas) if (d->active) d->pump(); }
        if (a.busy) a.left -= t;
    }
}
u64 AdcBlock::next() { u64 d = Never; for (const Unit& a : u) if (a.busy) d = std::min(d, a.left); return d; }
void AdcBlock::irq(Irqs& q) {
    for (int n = 0; n < 3; n++) {
        const u32 s = r(n, 0);
        if (fam == Family::L4 ? s & r(n, 4) & 0x1F : ((s & 2) && (r(n, 4) & 0x20)) || ((s & 0x20) && (r(n, 4) >> 26 & 1))) q.set(fam == Family::L4 && n == 2 ? 47 : 18);
    }
}
void AdcBlock::trigger(const std::string& t) {
    static const std::pair<u32, const char*> l4[] = {{4, "TIM3"}, {7, "TIM8"}, {9, "TIM1"}, {11, "TIM2"}, {12, "TIM4"}, {13, "TIM6"}, {14, "TIM15"}},
                                             f7[] = {{4, "TIM5"}, {7, "TIM8"}, {9, "TIM1"}, {11, "TIM2"}, {13, "TIM4"}, {14, "TIM6"}};
    for (int n = 0; n < 3; n++) {
        if (!u[size_t(n)].armed) continue;
        const u32 sel = fam == Family::L4 ? r(n, 0xC) >> 6 & 15 : r(n, 8) >> 24 & 15;
        auto hit = [&](const auto& tab) { for (auto [s, name] : tab) if (s == sel && t == name) return true; return false; };
        if (fam == Family::L4 ? hit(l4) : hit(f7)) start(n);
    }
}

// ================================================================ DAC
void Dac::write(u32 off, u32 val, u32 mask) {
    if (off == 4) { for (int c = 0; c < 2; c++) if ((val >> c & 1) && (reg(0) >> c * 16 & 4)) convert(c); return; }
    if (off == 0x2C || off == 0x30) return;
    Periph::write(off, val, mask);
    switch (off) {
    case 0x08: hold[0] = val & 0xFFF; break;
    case 0x0C: hold[0] = val >> 4 & 0xFFF; break;
    case 0x10: hold[0] = (val & 255) << 4; break;
    case 0x14: hold[1] = val & 0xFFF; break;
    case 0x18: hold[1] = val >> 4 & 0xFFF; break;
    case 0x1C: hold[1] = (val & 255) << 4; break;
    case 0x20: hold[0] = val & 0xFFF; hold[1] = val >> 16 & 0xFFF; break;
    case 0x24: hold[0] = val >> 4 & 0xFFF; hold[1] = val >> 20 & 0xFFF; break;
    case 0x28: hold[0] = (val & 255) << 4; hold[1] = val >> 4 & 0xFF0; break;
    }
    for (int c = 0; c < 2; c++) if (!(reg(0) >> c * 16 & 4)) reg(0x2C + u32(c) * 4) = hold[c];
    update();
}
void Dac::convert(int c) {
    const u32 cr = reg(0) >> c * 16; u32 v = hold[c];
    if (!(cr & 1)) return;
    const u32 wave = cr >> 6 & 3, amp = (2u << std::min(11u, cr >> 8 & 15)) - 1;
    if (wave >= 2) { v = std::min(4095u, v + tri[c]); if (up[c]) { if (++tri[c] >= amp) up[c] = false; } else if (--tri[c] == 0) up[c] = true; }
    else if (wave == 1) warn("-noise", "DAC 的雜訊波形尚未支援");
    reg(0x2C + u32(c) * 4) = v;
    if (cr >> 12 & 1) dreq |= 2u << c;
    update();
}
void Dac::trigger(const std::string& t) {
    static const char* src[] = {"TIM6", "TIM8", "TIM7", "TIM5", "TIM2", "TIM4", "", ""};
    m.mark(this);
    for (int c = 0; c < 2; c++) { const u32 cr = reg(0) >> c * 16; if ((cr & 5) == 5 && t == src[cr >> 3 & 7]) convert(c); }
}
void Dac::update() { for (int c = 0; c < 2; c++) m.dac[c] = reg(0) >> c * 16 & 1 ? reg(0x2C + u32(c) * 4) * m.vref / 4095 : -1; }

// ================================================================ RTC
namespace { int bcd(u32 v) { return int((v >> 4) * 10 + (v & 15)); } u32 toBcd(int v) { return u32(v / 10) << 4 | u32(v % 10); } }
void Rtc::power() { v.fill(0); reg(4) = 0x2101; reg(0x10) = 0x007F00FF; reg(0x14) = 0xFFFF; isr = 7; frac = 0; pre = 0; ss = 255; wut = wutPre = 0; }
double Rtc::clock() { const u32 b = m.rcc->reg(bdcr); if (!(b >> 15 & 1)) return 0; const u32 s = b >> 8 & 3; return s == 1 ? (b & 2 ? 32768 : 0) : s == 2 ? 32000 : s == 3 ? 1e6 : 0; }
u32 Rtc::read(u32 off, bool) { return off == 0x0C ? isr | 0x20 : off == 0x28 ? ss : off == 0x24 ? 0 : reg(off); }
void Rtc::write(u32 off, u32 val, u32 mask) {
    if (off == 0x0C) {
        const u32 keep = val | ~mask;
        isr &= keep | ~0x3F00u;
        if (mask & 0x80) { if (val & 0x80) isr |= 0xC0; else { if (isr & 0x40) { ss = reg(0x10) & 0x7FFF; pre = 0; frac = 0; isr |= 0x10; } isr &= ~0xC0u; } }
        return;
    }
    if (off == 0x28 || off == 0x24) return;
    if ((off == 0 || off == 4) && !(isr & 0x40)) { warn("-init", "RTC 未進入初始化模式就寫入時間或日期,寫入無效"); return; }
    const u32 old = reg(off);
    Periph::write(off, val, mask);
    if (off == 8) {
        const u32 up = reg(8) & ~old;
        if (up & 0x400) { wut = reg(0x14); wutPre = 0; }
        isr = (isr & ~7u) | (reg(8) & 0x100 ? 0 : 1) | (reg(8) & 0x200 ? 0 : 2) | (reg(8) & 0x400 ? 0 : 4);
    }
}
void Rtc::wake() { wut = reg(0x14); isr |= 0x400; if (reg(8) >> 14 & 1) { m.mark(m.exti); m.exti->line(lineWake); } }
void Rtc::alarms() {
    for (int k = 0; k < 2; k++) {
        if (!(reg(8) >> (8 + k) & 1)) continue;
        const u32 a = reg(0x1C + u32(k) * 4), s = reg(0x44 + u32(k) * 4), tr = reg(0), dr = reg(4), n = s >> 24 & 15;
        const u32 bits = n >= 15 ? 0x7FFF : (1u << n) - 1;
        if (n ? (ss ^ s) & bits : ss != (reg(0x10) & 0x7FFF)) continue;
        if (!(a >> 7 & 1) && ((a ^ tr) & 0x7F)) continue;
        if (!(a >> 15 & 1) && ((a ^ tr) & 0x7F00)) continue;
        if (!(a >> 23 & 1) && ((a ^ tr) & 0x7F0000)) continue;
        if (!(a >> 31) && (a >> 30 & 1 ? (a >> 24 & 7) != (dr >> 13 & 7) : (a >> 24 & 0x3F) != (dr & 0x3F))) continue;
        isr |= 0x100u << k;
        if (reg(8) >> (12 + k) & 1) { m.mark(m.exti); m.exti->line(lineAlarm); }
    }
}
void Rtc::second() {
    u32 tr = reg(0); int s = bcd(tr & 0x7F) + 1, mi = bcd(tr >> 8 & 0x7F), h = bcd(tr >> 16 & 0x3F);
    const bool h12 = reg(8) >> 6 & 1; if (h12) h = h % 12 + (tr >> 22 & 1 ? 12 : 0);
    if (s > 59) { s = 0; mi++; } if (mi > 59) { mi = 0; h++; }
    if (h > 23) {
        h = 0;
        static const int dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        const u32 dr = reg(4); int d = bcd(dr & 0x3F) + 1, mo = bcd(dr >> 8 & 0x1F), y = bcd(dr >> 16 & 0xFF), w = int(dr >> 13 & 7) % 7 + 1;
        if (d > dm[std::clamp(mo, 1, 12) - 1] + (mo == 2 && y % 4 == 0)) { d = 1; if (++mo > 12) { mo = 1; y = (y + 1) % 100; } }
        reg(4) = toBcd(d) | toBcd(mo) << 8 | u32(w) << 13 | toBcd(y) << 16;
    }
    reg(0) = toBcd(s) | toBcd(mi) << 8 | (h12 ? toBcd(h % 12 ? h % 12 : 12) | (h >= 12 ? 0x40 : 0) : toBcd(h)) << 16;
    if ((reg(8) & 0x404) == 0x404) { if (!wut) wake(); else wut--; }
}
void Rtc::subTick() { if (ss == 0 || ss > (reg(0x10) & 0x7FFF)) { ss = reg(0x10) & 0x7FFF; second(); } else ss--; alarms(); }
void Rtc::tick(u64 n) {
    const double clk = clock();
    if (clk <= 0 || (isr & 0x40)) return;
    frac += double(n) * clk / m.rcc->hclk;
    u64 t = u64(frac + 1e-7); frac -= double(t); if (frac < 0) frac = 0;
    if ((reg(8) & 0x404) == 0x400) {                                // RTCCLK/16、8、4、2
        const u32 div = 16u >> (reg(8) & 3); u64 w = (wutPre + t) / div; wutPre = u32((wutPre + t) % div);
        while (w > wut) { w -= wut + 1ull; wake(); }
        wut -= u32(w);
    }
    const u32 a = (reg(0x10) >> 16 & 127) + 1; u64 k = (pre + t) / a; pre = u32((pre + t) % a);
    while (k--) subTick();
}
u64 Rtc::next() {
    const double clk = clock();
    if (clk <= 0 || (isr & 0x40) || !(reg(8) & 0x700)) return Never;
    double t = 1e18;
    const u32 a = (reg(0x10) >> 16 & 127) + 1;
    if ((reg(8) & 0x404) == 0x400) t = std::min(t, double(wut + 1) * (16u >> (reg(8) & 3)) - wutPre);
    bool sub = false; for (int k = 0; k < 2; k++) if ((reg(8) >> (8 + k) & 1) && (reg(0x44 + u32(k) * 4) >> 24 & 15)) sub = true;
    if (sub) t = std::min(t, double(a) - pre);
    else if (reg(8) & 0x300 || (reg(8) & 0x404) == 0x404) t = std::min(t, (double(ss) + 1) * a - pre);
    return whole((t - frac) * m.rcc->hclk / clk);
}

// ================================================================ QUADSPI
void QuadSpi::reset() { Periph::reset(); sr = 0; busy = poll = armed = false; remain = 0; fifo.clear(); out.clear(); credit = 0; if (chip) { chip->mem->enabled = false; m.memoryChanged(); } }
u32 QuadSpi::status() {
    const u32 th = (reg(0) >> 8 & 31) + 1, n = u32(fifo.size());
    const bool ft = mode() == 0 ? (busy || armed) && remain && 32 - n >= std::min(th, remain) : mode() == 1 && (n >= th || (!remain && n));
    return sr | (ft ? 4 : 0) | (busy || (chip && chip->mem->enabled) ? 0x20 : 0) | n << 8;
}
double QuadSpi::perByte() { static const int w[] = {1, 1, 2, 4}; return ((reg(0) >> 24) + 1) * 8.0 / w[reg(0x14) >> 24 & 3] / (reg(0x14) >> 31 ? 2 : 1); }
u32 QuadSpi::read(u32 off, bool peek) {
    if (off == 8) return status();
    if (off != 0x20) return off == 0xC ? 0 : reg(off);
    if (poll || mode() == 2) return reg(0x20);
    u32 val = 0; const size_t n = std::min(size_t(m.accessSize), fifo.size());
    for (size_t i = 0; i < n; i++) val |= u32(fifo[i]) << i * 8;
    if (!peek) { fifo.erase(fifo.begin(), fifo.begin() + i64(n)); if (mode() == 1 && !remain && fifo.empty() && busy) done(); }
    return val;
}
void QuadSpi::done() { busy = poll = false; sr |= 2; }
void QuadSpi::abort() { busy = poll = armed = false; remain = 0; fifo.clear(); out.clear(); if (chip && chip->mem->enabled) { chip->mem->enabled = false; m.memoryChanged(); } }
void QuadSpi::write(u32 off, u32 val, u32 mask) {
    switch (off) {
    case 0x00: Periph::write(off, val, mask); if (val & mask & 2) { abort(); reg(0) &= ~2u; sr |= 2; } return;
    case 0x08: return;
    case 0x0C: sr &= ~(val & 0x1B); return;
    case 0x20:
        if (mode() != 0 || !(busy || armed)) return;
        if (armed) { armed = false; busy = true; remain = reg(0x10) + 1; credit = -40; sr &= ~2u; }        // 有資料的間接寫入由第一筆 DR 寫入啟動
        for (int i = 0; i < m.accessSize && remain; i++, remain--) { const u8 b = u8(val >> i * 8); fifo.push_back(b); out.push_back(b); }
        return;
    }
    if ((busy || (chip && chip->mem->enabled)) && off != 0x30) { if (((reg(off) ^ val) & mask) != 0) warn("-busy", "QUADSPI 忙碌時修改設定暫存器,真實硬體會忽略"); return; }
    Periph::write(off, val, mask);
    if (!(reg(0) & 1)) return;
    const bool addr = reg(0x14) >> 10 & 3;
    if (off == 0x14 || off == 0x18 || off == 0x10) {
        armed = mode() == 0 && (reg(0x14) >> 24 & 3);
        if (armed) { fifo.clear(); out.clear(); remain = reg(0x10) + 1; return; }
    }
    if ((off == 0x14 && (!addr || mode() == 3)) || (off == 0x18 && addr)) start();
}
void QuadSpi::start() {
    if (mode() == 3) { if (chip) { chip->mem->enabled = true; m.memoryChanged(); } return; }
    const bool data = reg(0x14) >> 24 & 3;
    busy = true; fifo.clear(); out.clear(); credit = -40; sr &= ~2u; remain = data ? reg(0x10) + 1 : 0;
    if (mode() == 2) { poll = true; return; }
    if (mode() == 1 && chip) out = chip->read(u8(reg(0x14)), reg(0x18), std::min(remain, chip->mem->size()));
}
void QuadSpi::tick(u64 n) {
    if (!busy) return;
    credit += double(n);
    if (poll) {
        if (credit < 0 || !chip) return;
        const u8 c = u8(reg(0x14)); const u32 st = chip->read(c, 0, 1)[0];
        reg(0x20) = st;
        if ((st & reg(0x24)) == (reg(0x28) & reg(0x24))) { sr |= 8; if (reg(0) >> 22 & 1) { busy = poll = false; } }
        credit = -std::max(40.0, double(reg(0x2C) & 0xFFFF) * ((reg(0) >> 24) + 1));
        return;
    }
    const double per = perByte();
    if (mode() == 1) {
        while (credit >= per && remain && fifo.size() < 32) { const size_t i = reg(0x10) + 1 - remain; fifo.push_back(i < out.size() ? out[i] : 0xFF); remain--; credit -= per; if ((reg(0) & 4) && fifo.size() >= (reg(0) >> 8 & 31) + 1) for (Dma* d : m.dmas) if (d->active) d->pump(); }
        if (fifo.size() >= 32) credit = std::min(credit, per);
        if (!remain) { sr |= 2; if (fifo.empty()) busy = false; }
        return;
    }
    while (credit >= per && !fifo.empty()) { fifo.pop_front(); credit -= per; if ((reg(0) & 4) && remain) for (Dma* d : m.dmas) if (d->active) d->pump(); }
    if (fifo.empty()) credit = std::min(credit, per);
    if (!remain && fifo.empty() && credit >= 0) { if (chip) chip->command(u8(reg(0x14)), reg(0x18), out); out.clear(); done(); }
}
u64 QuadSpi::next() {
    if (!busy) return Never;
    if (poll) { const double a = chip && chip->readyAt() > m.syncedAt ? double(chip->readyAt() - m.syncedAt) : 0; return whole(std::max(-credit, a)); }
    const double per = perByte(); const u32 th = (reg(0) >> 8 & 31) + 1;
    if (mode() == 1) {
        if (!remain || fifo.size() >= 32) return Never;
        const double want = fifo.size() < th ? std::min(double(th - fifo.size()), double(remain)) : std::min(double(32 - fifo.size()), double(remain));
        return whole(per * want - credit);
    }
    if (!fifo.empty()) return whole(per * std::max(1.0, remain ? double(fifo.size()) - std::min(32.0 - th, double(fifo.size()) - 1) : double(fifo.size())) - credit);
    return !remain ? whole(-credit) : Never;
}

// ================================================================ 段式 LCD / FMC
void LcdGlass::write(u32 off, u32 val, u32 mask) {
    if (off == 12) { flags &= ~(val & 10); return; }
    if (off == 8) { if (val & 4) { for (u32 i = 0; i < 16; i++) shown[i] = reg(0x14 + i * 4); flags |= 8; } return; }
    Periph::write(off, val, mask);
}
void Fmc::write(u32 off, u32 val, u32 mask) {
    Periph::write(off, val, mask);
    if (off != 0x150 || !sdram || !(val & 0x10)) return;
    switch (val & 7) {
    case 1: stage = 1; break;
    case 2: if (stage == 1) stage = 2; break;
    case 3: if (stage == 2) stage = 3; break;
    case 4:
        if (stage != 3) { warn("-seq", "SDRAM 初始化順序錯誤(應為:時脈啟用 → PALL → 自動更新 → 載入模式)"); break; }
        sdram->enabled = true; m.memoryChanged();
        break;
    case 5: case 6: warn("-lp", "SDRAM 的自我更新 / 省電模式不影響模擬"); break;
    }
}

// ================================================================ LTDC / DMA2D
u32 decodePixel(u32 fmt, const u8* p, u32 i, const u32* clut, u32 color) {
    auto five = [](u32 x) { return x << 3 | x >> 2; };
    switch (fmt) {
    case 0: { u32 v; std::memcpy(&v, p + i * 4, 4); return v; }
    case 1: return 0xFF000000 | p[i * 3] | u32(p[i * 3 + 1]) << 8 | u32(p[i * 3 + 2]) << 16;
    case 2: { const u32 v = loadLe(p + i * 2, 2), g = v >> 5 & 63; return 0xFF000000 | five(v >> 11) << 16 | (g << 2 | g >> 4) << 8 | five(v & 31); }
    case 3: { const u32 v = loadLe(p + i * 2, 2); return (v >> 15 ? 0xFF000000 : 0) | five(v >> 10 & 31) << 16 | five(v >> 5 & 31) << 8 | five(v & 31); }
    case 4: { const u32 v = loadLe(p + i * 2, 2); return (v >> 12) * 0x11000000 | (v >> 8 & 15) * 0x110000 | (v >> 4 & 15) * 0x1100 | (v & 15) * 0x11; }
    case 5: return clut[p[i]];
    case 6: return (clut[p[i] & 15] & 0xFFFFFF) | (p[i] >> 4) * 0x11000000u;
    case 7: return (clut[p[i * 2]] & 0xFFFFFF) | u32(p[i * 2 + 1]) << 24;
    case 8: return clut[p[i / 2] >> (i & 1) * 4 & 15];
    case 9: return (color & 0xFFFFFF) | u32(p[i]) << 24;
    default: return (color & 0xFFFFFF) | (p[i / 2] >> (i & 1) * 4 & 15) * 0x11000000u;
    }
}
void Ltdc::reset() {
    Periph::reset(); reg(0x18) = 0x2220; isr = 0; pos = 0; reload = false;
    for (u32 l = 0; l < 2; l++) { reg(0x98 + l * 0x80) = 0xFF; reg(0xA0 + l * 0x80) = 0x607; }
    activate();
}
double Ltdc::frame() { const double clk = m.rcc->kernelClock(*this); return clk > 0 ? ((reg(0x14) >> 16 & 0xFFF) + 1.0) * ((reg(0x14) & 0x7FF) + 1.0) * m.rcc->hclk / clk : 0; }
u32 Ltdc::read(u32 off, bool) {
    if (off == 0x38) return isr;
    if (off == 0x3C) return 0;
    if (off == 0x24) return reload ? 2 : 0;
    const double f = frame();
    if (off == 0x44 || off == 0x48) {
        if (f <= 0) return 0;
        const double lines = (reg(0x14) & 0x7FF) + 1.0, y = pos / f * lines; const u32 ly = u32(y), lx = u32((y - ly) * ((reg(0x14) >> 16 & 0xFFF) + 1));
        if (off == 0x44) return lx << 16 | ly;
        return (ly <= (reg(8) & 0x7FF) ? 4 : 0) | (lx <= (reg(8) >> 16) ? 8 : 0) | (ly > (reg(12) & 0x7FF) && ly <= (reg(16) & 0x7FF) ? 1 : 0) | (lx > (reg(12) >> 16) && lx <= (reg(16) >> 16) ? 2 : 0);
    }
    return reg(off);
}
void Ltdc::write(u32 off, u32 val, u32 mask) {
    if (off == 0x3C) { isr &= ~val; return; }
    if (off == 0x38 || off == 0x44 || off == 0x48) return;
    if (off == 0xC4 || off == 0x144) { clut[off >> 8][val >> 24] = 0xFF000000 | (val & 0xFFFFFF); return; }
    if (off == 0x24) { if (val & 1) { activate(); isr |= 8; } if (val & 2) { reload = true; if (frame() <= 0 || !on()) { reload = false; activate(); isr |= 8; } } return; }
    Periph::write(off, val, mask);
    if (off < 0x84) act[off >> 2] = reg(off);
}
void Ltdc::tick(u64 n) {
    const double f = frame();
    if (!on() || f <= 0) return;
    const double lines = (reg(0x14) & 0x7FF) + 1.0, at = (reg(0x40) & 0x7FF) / lines * f, end = ((reg(0x10) & 0x7FF) + 1) / lines * f;
    double t = double(n);
    for (int guard = 0; t > 0 && guard < 4; guard++) {
        const double to = std::min(pos + t, f);
        if (at >= pos && at < to) isr |= 1;
        if (reload && end >= pos && end < to) { reload = false; activate(); isr |= 8; }
        t -= to - pos; pos = to >= f ? 0 : to;
        if (t > f) t = std::fmod(t, f) + f;
    }
}
u64 Ltdc::next() {
    const double f = frame();
    if (!on() || f <= 0 || (!(reg(0x34) & 1) && !reload)) return Never;
    const double lines = (reg(0x14) & 0x7FF) + 1.0; double d = 1e18;
    auto to = [&](double at) { double x = at - pos; if (x < 0) x += f; d = std::min(d, x + 1); };
    if (reg(0x34) & 1) to((reg(0x40) & 0x7FF) / lines * f);
    if (reload) to(((reg(0x10) & 0x7FF) + 1) / lines * f);
    return whole(d);
}
void Ltdc::render(std::vector<u32>& px, int& w, int& h) {
    const u32 bp = act[0x0C >> 2], aw = act[0x10 >> 2];
    w = std::clamp(int(aw >> 16 & 0xFFF) - int(bp >> 16 & 0xFFF), 0, 1024); h = std::clamp(int(aw & 0x7FF) - int(bp & 0x7FF), 0, 768);
    px.assign(size_t(w) * size_t(h), 0xFF000000 | (act[0x2C >> 2] & 0xFFFFFF));
    for (u32 l = 0; l < 2; l++) {
        auto R = [&](u32 off) { return act[(off + l * 0x80) >> 2]; };
        if (!(R(0x84) & 1)) continue;
        const int x0 = int(R(0x88) & 0xFFF) - int(bp >> 16 & 0xFFF) - 1, x1 = int(R(0x88) >> 16 & 0xFFF) - int(bp >> 16 & 0xFFF) - 1;
        const int y0 = int(R(0x8C) & 0x7FF) - int(bp & 0x7FF) - 1, y1 = int(R(0x8C) >> 16 & 0x7FF) - int(bp & 0x7FF) - 1;
        const u32 fmt = R(0x94) & 7, ca = R(0x98) & 255, pitch = R(0xB0) >> 16 & 0x1FFF, dc = R(0x9C); const bool key = R(0x84) >> 1 & 1;
        const bool pa1 = (R(0xA0) >> 8 & 7) == 6, pa2 = (R(0xA0) & 7) == 7;
        for (int y = 0; y < h; y++) {
            const bool inY = y >= y0 && y <= y1;
            const u8* src = inY && x1 >= x0 ? m.span(R(0xAC) + u32(y - y0) * pitch, u32(x1 - x0 + 1) * kPixelBits[fmt] / 8) : nullptr;
            if (inY && !src) warn("-fb", "LTDC 的畫面緩衝區 0x" + hex8(R(0xAC)) + " 不在可讀取的記憶體");
            u32* line = &px[size_t(y) * size_t(w)];
            for (int x = 0; x < w; x++) {
                u32 c = dc;
                if (src && x >= x0 && x <= x1) { c = decodePixel(fmt, src, u32(x - x0), clut[l].data(), 0); if (key && (c & 0xFFFFFF) == (R(0x90) & 0xFFFFFF)) c = 0; }
                const u32 pa = c >> 24, f1 = pa1 ? pa * ca / 255 : ca, f2 = 255 - (pa2 ? pa * ca / 255 : ca);
                if (f1 == 255 && f2 == 0) { line[x] = c | 0xFF000000; continue; }
                if (!f1 && f2 == 255) continue;
                u32 o = 0xFF000000;
                for (int s = 0; s < 24; s += 8) o |= std::min(255u, ((c >> s & 255) * f1 + (line[x] >> s & 255) * f2 + 127) / 255) << s;
                line[x] = o;
            }
        }
    }
}

void Dma2d::write(u32 off, u32 val, u32 mask) {
    if (off >= 0x400) { clut[off >> 11 & 1][off >> 2 & 255] = val; return; }
    if (off == 4) return;
    if (off == 8) { isr &= ~val; return; }
    Periph::write(off, val, mask);
    if (off == 0) { if (val & 4) { left = 0; reg(0) &= ~5u; } else if (val & mask & 1) run(); }
    if (off == 0x1C || off == 0x24) {
        u32& c = reg(off);
        if (c & 0x20) {                                             // 載入 CLUT
            c &= ~0x20u;
            const int bg = off == 0x24; const bool rgb = c >> 4 & 1; const u32 n = (c >> 8 & 255) + 1;
            if (const u8* p = m.span(reg(bg ? 0x30 : 0x2C), n * (rgb ? 3 : 4))) for (u32 i = 0; i < n; i++) clut[bg][i] = decodePixel(rgb ? 1 : 0, p, i, nullptr, 0);
            else isr |= 8;
            isr |= 0x10;
        }
    }
}
void Dma2d::run() {
    const u32 mode = reg(0) >> 16 & 3, w = reg(0x44) >> 16 & 0x3FFF, h = reg(0x44) & 0xFFFF, of = reg(0x34) & 7;
    static const u32 obits[] = {32, 24, 16, 16, 16, 16, 16, 16};
    const u32 obpp = mode == 0 ? kPixelBits[std::min(10u, reg(0x1C) & 15)] : obits[of];
    left = std::max<u64>(16, u64(w) * h * (mode == 2 ? 2 : 1));
    auto alpha = [](u32 c, u32 pfc) { const u32 a = pfc >> 24, am = pfc >> 16 & 3; return am == 0 ? c : (c & 0xFFFFFF) | (am == 1 ? a : (c >> 24) * a / 255) << 24; };
    for (u32 y = 0; y < h; y++) {
        const u32 dst = reg(0x3C) + y * ((w + (reg(0x40) & 0x3FFF)) * obpp / 8), len = w * obpp / 8;
        u32 off = 0; Memory* out = nullptr;
        try { out = m.region(dst, off); } catch (const Fault&) {}
        if (!out || !out->writable || out == &m.flash || u64(off) + len > out->size()) { isr |= 1; m.log(name + "-te", "DMA2D 的輸出位址 0x" + hex8(dst) + " 無法寫入", true); left = 0; reg(0) &= ~1u; return; }
        u8* o = &out->data[off];
        const u32 ff = std::min(10u, reg(0x1C) & 15), bf = std::min(10u, reg(0x24) & 15);
        const u8 *fg = nullptr, *bg = nullptr;
        if (mode != 3) {
            fg = m.span(reg(0x0C) + y * ((w + (reg(0x10) & 0x3FFF)) * kPixelBits[ff] / 8), w * kPixelBits[ff] / 8);
            if (mode == 2) bg = m.span(reg(0x14) + y * ((w + (reg(0x18) & 0x3FFF)) * kPixelBits[bf] / 8), w * kPixelBits[bf] / 8);
            if (!fg || (mode == 2 && !bg)) { isr |= 1; m.log(name + "-te2", "DMA2D 的來源位址無法讀取", true); left = 0; reg(0) &= ~1u; return; }
        }
        if (mode == 0) { std::memmove(o, fg, len); continue; }
        for (u32 x = 0; x < w; x++) {
            u32 c, raw = 0; bool isRaw = false;
            if (mode == 3) { raw = reg(0x38); isRaw = true; c = 0; }
            else {
                c = alpha(decodePixel(ff, fg, x, clut[0], reg(0x20)), reg(0x1C));
                if (mode == 2) {
                    const u32 b = alpha(decodePixel(bf, bg, x, clut[1], reg(0x28)), reg(0x24)), af = c >> 24, ab = b >> 24, am = af * ab / 255, ao = af + ab - am;
                    u32 r = ao << 24;
                    if (ao) for (int s = 0; s < 24; s += 8) r |= ((c >> s & 255) * af + (b >> s & 255) * (ab - am)) / ao << s;
                    c = r;
                }
            }
            if (!isRaw) switch (of) {
                case 0: case 1: raw = c; break;
                case 2: raw = (c >> 8 & 0xF800) | (c >> 5 & 0x7E0) | (c >> 3 & 31); break;
                case 3: raw = (c >> 16 & 0x8000) | (c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 31); break;
                default: raw = (c >> 16 & 0xF000) | (c >> 12 & 0xF00) | (c >> 8 & 0xF0) | (c >> 4 & 15);
            }
            if (obpp == 32) std::memcpy(o + x * 4, &raw, 4);
            else if (obpp == 24) { o[x * 3] = u8(raw); o[x * 3 + 1] = u8(raw >> 8); o[x * 3 + 2] = u8(raw >> 16); }
            else { o[x * 2] = u8(raw); o[x * 2 + 1] = u8(raw >> 8); }
        }
    }
    m.cpu.dirty = true;
}

// 玻璃 LCD 的段接線(MB1184):每位依序為 E/D/P/N、M/C/COL/DP、B/A/K/J、G/F/Q/H 所在的 MCU 段編號
static const u8 glassSeg[6][4] = {{4, 23, 22, 3}, {6, 13, 12, 5}, {15, 29, 28, 14}, {31, 33, 32, 30}, {35, 25, 24, 34}, {17, 8, 9, 26}};
u16 LcdGlass::digit(int d) const {
    u16 v = 0;
    for (u32 com = 0; com < 4; com++)
        for (u32 b = 0; b < 4; b++) { const u32 s = glassSeg[d][b]; if (shown[com * 2 + s / 32] >> s % 32 & 1) v |= u16(1u << ((3 - com) * 4 + b)); }
    return v;
}
int LcdGlass::bars() const { return int((shown[6] >> 8 & 1) | (shown[4] >> 8 & 1) << 1 | (shown[6] >> 25 & 1) << 2 | (shown[4] >> 25 & 1) << 3); }
