#include "periph.h"
#include <algorithm>
#include <cmath>

namespace { u32 merge(u32 o, u32 v, u32 m) { return (o & ~m) | (v & m); } constexpr u64 Never = ~0ull; }

// ---------------------------------------------------------------- RCC
void Rcc::setDividers(u32 hp, u32 p1, u32 p2) {
    static const u32 hdiv[] = {2, 4, 8, 16, 64, 128, 256, 512};
    ahbDiv = hp < 8 ? 1 : hdiv[hp - 8];
    hclk = u32(std::lround(sysclk / ahbDiv)); pclk[0] = hclk;
    for (int b = 1; b < 3; b++) { const u32 p = b == 1 ? p1 : p2, d = p < 4 ? 1 : 2u << (p - 4); pclk[b] = double(hclk) / d; timDiv[b] = d <= 2 ? 1 : d / 2; }
    m.clockChanged();
}
double RccF0::kernelClock(const Periph& p) {
    if (p.name == "USART1") { const u32 s = reg(0x30) & 3; if (s == 1) return sysclk; if (s == 3) return 8e6; if (s == 2) return 32768; }
    return pclk[1];
}
void RccF0::reset() { Periph::reset(); reg(0) = 0x83; reg(0x14) = 0x14; reg(0x24) = 0x0C000000; reg(0x34) = 0x80; update(); }
void RccF0::write(u32 off, u32 val, u32 mask) {
    u32 n = merge(reg(off), val, mask);
    switch (off) {
    case 0x00: {
        static const u32 inUse[] = {1, 1u << 16, 1u << 24, 0};
        n |= inUse[reg(4) >> 2 & 3];                                 // 使用中的時脈來源不能關閉
        n &= ~(1u << 1 | 1u << 17 | 1u << 25);
        n |= (n & (1u | 1u << 16 | 1u << 24)) << 1;                  // 立即就緒
        break;
    }
    case 0x04:
        if ((reg(0) & 1u << 24) && ((n ^ reg(4)) & 0x3F0000)) {
            warn("-pll", "PLL 開啟時修改了 PLL 設定,真實硬體會忽略這次修改");
            n = (n & ~0x3F0000u) | (reg(4) & 0x3F0000);
        }
        break;
    case 0x0C: case 0x10: case 0x28: reg(off) = n; m.peripheralReset(off, n); return;
    case 0x08: n = 0; break;
    case 0x24: n = ((val & mask & 1u << 24) ? 0 : reg(0x24) & 0xFF000000) | (n & 1) | (n & 1) << 1; break;
    case 0x34: case 0x20: n = (n & ~2u) | (n & 1) << 1; break;
    }
    reg(off) = n;
    if (off == 0 || off == 4 || off == 0x2C || off == 0x30) update();
}
void RccF0::update() {
    const double HSI = 8e6, HSE = 8e6;
    const u32 cr = reg(0); u32 cfgr = reg(4);
    const u32 ready[] = {cr & 2, cr & 1u << 17, cr & 1u << 25};
    const u32 sw = cfgr & 3, use = sw < 3 && ready[sw] ? sw : cfgr >> 2 & 3;
    reg(4) = cfgr = (cfgr & ~0xCu) | use << 2;
    const double pll = (cfgr >> 16 & 1 ? HSE / ((reg(0x2C) & 15) + 1) : HSI / 2) * std::min(16u, (cfgr >> 18 & 15) + 2);
    sysclk = use == 0 ? HSI : use == 1 ? HSE : pll;
    source = use == 0 ? "HSI" : use == 1 ? "HSE" : "PLL";
    setDividers(cfgr >> 4 & 15, cfgr >> 8 & 7, cfgr >> 8 & 7);
}

// ---------------------------------------------------------------- FLASH
void FlashF0::program(u32 a, u32 off, int size, u32 val) {
    if ((reg(0x10) & 0x81) != 1) throw Fault{"寫入 Flash 0x" + hex8(a) + ",但 Flash 未解鎖或未設定 PG", a};
    if (size != 2) throw Fault{"Flash 只能以 16 位元寫入", a};
    u8* p = &m.flash.data[off];
    const bool ok = loadLe(p, 2) == 0xFFFF || val == 0;
    if (ok) { p[0] = u8(val); p[1] = u8(val >> 8); }
    else m.log("flash-pg", "寫入未抹除的 Flash 0x" + hex8(a) + " (PGERR)");
    reg(0x0C) |= ok ? 0x20 : 0x04;
}
void FlashF0::reset() { Periph::reset(); reg(0) = 0x30; reg(0x10) = 0x80; reg(0x1C) = 0x03FFFFF2; reg(0x20) = ~0u; key = 0; }
void FlashF0::write(u32 off, u32 val, u32 mask) {
    switch (off) {
    case 0x00: reg(0) = (val & mask & 0x17) | (val & 0x10) << 1; m.clockChanged(); break;
    case 0x04:
        if (key == 0 && val == 0x45670123) key = 1;
        else if (key == 1 && val == 0xCDEF89AB) { reg(0x10) &= ~0x80u; key = 0; }
        else key = -1;
        break;
    case 0x0C: reg(0x0C) &= ~(val & mask & 0x34); break;
    case 0x10:
        if ((reg(0x10) & 0x80) && !(val & 0x80)) break;
        reg(0x10) = merge(reg(0x10), val, mask) & ~0x40u;
        if (val & mask & 0x40) {
            if (reg(0x10) & 2) m.eraseFlash(reg(0x14) & ~(m.flashPage - 1), m.flashPage);
            else if (reg(0x10) & 4) m.eraseFlash(m.flash.base, m.flash.size());
            reg(0x0C) |= 0x20;
        }
        break;
    case 0x14: reg(0x14) = val; break;
    }
}
void FlashF0::irq(Irqs& q) { const u32 cr = reg(0x10), s = reg(0x0C); if (((cr & 0x1000) && (s & 0x20)) || ((cr & 0x400) && (s & 0x14))) q.set(3); }

// ---------------------------------------------------------------- GPIO
void Gpio::reset() {
    Periph::reset();
    reg(0) = rModer; reg(0x0C) = rPupdr; reg(8) = rSpeed;
    resolve(); recalc();
}
void Gpio::resolve() {
    fn.fill(nullptr);
    for (const auto& f : m.pinFunctions) if (f.port == index && mode(f.pin) == 2 && af(f.pin) == f.af && !fn[size_t(f.pin)]) fn[size_t(f.pin)] = &f;
}
Level Gpio::level(int p) {
    const u32 pull = reg(0x0C) >> p * 2 & 3;
    const Level passive = ext[size_t(p)] != Level::Z ? ext[size_t(p)] : pull == 1 ? Level::High : pull == 2 ? Level::Low : Level::Z;
    switch (mode(p)) {
    case 1: {
        const u32 o = reg(0x14) >> p & 1;
        return o && (reg(4) >> p & 1) ? passive : o ? Level::High : Level::Low;
    }
    case 2:
        if (const PinFunction* f = m.function(index, p)) { const Level l = f->periph->output(f->signal); if (l != Level::Z) return l; }
        return passive;
    case 3: return Level::Z;
    default: return passive;
    }
}
void Gpio::recalc() {
    u32 n = 0;
    for (int p = 0; p < 16; p++) if (level(p) == Level::High) n |= 1u << p;
    const u32 changed = n ^ idr;
    idr = n;
    if (changed) m.pinEdges(index, changed, n);
}
u32 Gpio::read(u32 off, bool peek) {
    if (off == 0x10) {
        if (!peek) { recalc(); return idr; }
        u32 n = 0; for (int p = 0; p < 16; p++) if (level(p) == Level::High) n |= 1u << p; return n;
    }
    return off == 0x18 || off == 0x28 ? 0 : reg(off);
}
void Gpio::write(u32 off, u32 val, u32 mask) {
    val &= mask;
    switch (off) {
    case 0x10: return;
    case 0x14: reg(0x14) = merge(reg(0x14), val, mask) & 0xFFFF; break;
    case 0x18: reg(0x14) = (reg(0x14) & ~(val >> 16)) | (val & 0xFFFF); break;
    case 0x28: reg(0x14) &= ~val; break;
    default: Periph::write(off, val, mask);
    }
    if (!off || off == 0x20 || off == 0x24) resolve();
    recalc();
}

// ---------------------------------------------------------------- EXTI
void Exti::edges(int port, u32 changed, u32 now) {
    for (int p = 0; p < 16; p++)
        if ((changed >> p & 1) && m.syscfg->port(p) == port && (reg(now >> p & 1 ? 8 : 0xC) >> p & 1)) trigger(1u << p);
}
void Exti::trigger(u32 bits) {
    reg(0x14) |= bits & reg(0);
    if (bits & reg(4)) { m.cpu.event = true; m.cpu.attention(); }
}
void Exti::write(u32 off, u32 val, u32 mask) {
    val &= mask;
    if (off == 0x14) { reg(0x14) &= ~val; reg(0x10) &= ~val; }
    else if (off == 0x10) { const u32 rise = val & ~reg(0x10); reg(0x10) |= val; trigger(rise); }
    else Periph::write(off, val, mask);
}
void Exti::irq(Irqs& q) { const u32 p = reg(0x14) & reg(0); if (p) for (size_t i = 0; i < lines.size(); i++) if ((p >> i & 1) && lines[i] >= 0) q.set(lines[i]); }

// ---------------------------------------------------------------- 計時器
void Timer::reset() {
    Periph::reset(); reg(0x2C) = top(); dreq = 0;
    cnt = pscCnt = psc = rep = sr = 0; arr = top(); frac = 0;
    for (int c = 0; c < 4; c++) ccr[c] = ref[c] = 0;
}
void Timer::write(u32 off, u32 val, u32 mask) {
    switch (off) {
    case 0x10: sr &= val | ~mask; return;
    case 0x24: cnt = val & top(); return;
    case 0x14:
        if (val & 1) {
            loadShadow(); cnt = down() ? arr : 0; pscCnt = 0; frac = 0; rep = cfg.rcr ? reg(0x30) : 0;
            if (!(cr1() & 6)) { sr |= 1; dreq |= reg(0x0C) >> 8 & 1; }
            if (onUpdate && (reg(4) >> 4 & 7) == 2) onUpdate();
        }
        for (int c = 0; c < cfg.ch; c++) if (val & (2u << c)) { sr |= 2u << c; dreq |= reg(0x0C) >> 8 & (2u << c); }
        return;
    }
    Periph::write(off, val, mask);
    if (off == 0) { if (reg(0) & 0x60) warn("-cms", name + " 的中央對齊模式尚未支援,以向上計數模擬"); }
    else if (off == 0x2C) { reg(0x2C) &= top(); if (!(cr1() & 0x80)) arr = reg(0x2C); }
    else if (off >= 0x34 && off <= 0x40) { const int c = int(off - 0x34) / 4; if (!(ccmr(c) & 8)) ccr[c] = reg(off) & top(); }
    else if (off == 8) { if (reg(8) & 7) warn("-smcr", name + " 的從模式 / 編碼器模式尚未支援"); }
    else if (off == 0x18 || off == 0x1C) {
        for (int c = 0; c < cfg.ch; c++) {
            if (ccmr(c) & 3) warn("-ic", name + " 的輸入捕捉尚未支援");
            if (ocMode(c) == 4) ref[c] = 0;
            if (ocMode(c) == 5) ref[c] = 1;
        }
    } else if (off == 0x0C) { dreq &= reg(0x0C) >> 8; if ((reg(0x0C) & 0x5F00) && m.dmas.empty()) m.log("dma", "韌體啟用了 DMA 請求,但 DMA 尚未模擬"); }
}
void Timer::loadShadow() {
    psc = reg(0x28) & 0xFFFF; arr = reg(0x2C) & top();
    for (u32 c = 0; c < 4; c++) ccr[c] = reg(0x34 + c * 4) & top();
}
void Timer::matched(int c) {
    sr |= 2u << c; dreq |= reg(0x0C) >> 8 & (2u << c);
    switch (ocMode(c)) { case 1: ref[c] = 1; break; case 2: ref[c] = 0; break; case 3: ref[c] ^= 1; break; }
}
void Timer::overflow() {
    cnt = down() ? arr : 0;
    if (rep) { rep--; return; }
    if (cr1() & 2) return;
    loadShadow();
    if (down()) cnt = arr;
    rep = cfg.rcr ? reg(0x30) : 0;
    sr |= 1; dreq |= reg(0x0C) >> 8 & 1;
    if (onUpdate && (reg(4) >> 4 & 7) == 2) onUpdate();
    if (cr1() & 8) reg(0) &= ~1u;
}
Level Timer::levelAt(int c, u32 count) {
    const bool comp = c >= 4;                                       // CHxN
    if (comp) c -= 4;
    const u32 cc = reg(0x20) >> c * 4 & 15;
    if (!(cc & (comp ? 4 : 1)) || (cfg.moe && !(reg(0x44) & 0x8000))) return Level::Z;
    const u32 mode = ocMode(c);
    u32 l = ref[c];
    if (mode >= 6) { l = down() ? count <= ccr[c] : count < ccr[c]; if (mode == 7) l ^= 1; }
    if (comp) return ((cc & 1 ? l ^ 1 : l) ^ (cc >> 3 & 1)) ? Level::High : Level::Low;
    return (l ^ (cc >> 1 & 1)) ? Level::High : Level::Low;
}
void Timer::emitEdges(int c, u32 count, u64 cyc) {
    m.traceSignal(this, c, levelAt(c, count), cyc);
    if (reg(0x20) >> c * 4 & 4) m.traceSignal(this, c + 4, levelAt(c + 4, count), cyc);
}
void Timer::tick(u64 n) {
    if (!(cr1() & 1)) return;
    const u64 div = m.rcc->timDiv[gate.bus], start = m.syncedAt - n, fracOld = frac;
    if (div > 1) { const u64 t = frac + n; n = t / div; frac = t % div; }
    const bool tr = m.tracing() && cfg.ch;
    u64 used = 0;
    auto when = [&](u64 t) { return start + t * div - (div > 1 ? fracOld : 0); };
    while (n > 0 && (cr1() & 1) && arr) {
        const bool dn = down(), beyond = !dn && cnt > arr;
        const u64 per = u64(psc) + 1, first = per > pscCnt ? per - pscCnt : 1;
        if (n < first) { pscCnt += u32(n); return; }
        const u64 toWrap = dn ? u64(cnt) + 1 : beyond ? u64(top()) + 1 - cnt : u64(arr) - cnt + 1;
        const u64 steps = std::min(1 + (n - first) / per, toWrap);
        const u32 old = cnt;
        const bool wrap = steps == toWrap;
        const i64 end = dn ? i64(old) - i64(steps) : wrap ? (beyond ? i64(top()) : i64(arr)) : i64(old) + i64(steps);
        for (int c = 0; c < cfg.ch; c++) {
            const i64 q = ccr[c];
            if (dn ? q < old && q >= end : q > old && q <= end) {
                matched(c);
                if (tr) emitEdges(c, u32(q), when(used + first + (u64(dn ? old - q : q - old) - 1) * per));
            }
        }
        const u64 consumed = first + (steps - 1) * per;
        n -= consumed; used += consumed; pscCnt = 0;
        if (!wrap) { cnt = u32(end); continue; }
        if (beyond) cnt = 0; else overflow();
        for (int c = 0; c < cfg.ch; c++) {
            if (ccr[c] == cnt) matched(c);
            if (tr) emitEdges(c, cnt, when(used));
        }
    }
}
u64 Timer::next() {
    if (!(cr1() & 1) || !arr) return Never;
    const u32 dier = reg(0x0C) | (m.dmas.empty() ? 0 : reg(0x0C) >> 8 & 0x1F);
    const u32 seen = m.dmas.empty() ? sr : sr & (reg(0x0C) >> 8 & 0x1F ? 0 : ~0u);   // DMA 請求不受旗標是否清除影響
    const bool dn = down(), beyond = !dn && cnt > arr;
    const u64 toWrap = dn ? u64(cnt) + 1 : beyond ? u64(top()) + 1 - cnt : u64(arr) - cnt + 1;
    u64 best = ((dier & 1) && !(seen & 1)) || (onUpdate && (reg(4) >> 4 & 7) == 2) ? toWrap : Never;
    for (int c = 0; c < cfg.ch; c++) {
        if (!(dier & (2u << c)) || (seen & (2u << c))) continue;
        const i64 dist = dn ? i64(cnt) - ccr[c] : i64(ccr[c]) - cnt;
        best = std::min(best, dist > 0 ? u64(dist) : toWrap);
    }
    if (best == Never) return best;
    const u64 per = u64(psc) + 1, first = per > pscCnt ? per - pscCnt : 1;
    const u64 t = (first + (best - 1) * per) * m.rcc->timDiv[gate.bus];
    return t > frac ? t - frac : 1;
}
void Timer::irq(Irqs& q) { const u32 f = sr & reg(0x0C); if (f & 1) q.set(cfg.irqUp); if (f & 0x1E) q.set(cfg.irqCc); }

// ---------------------------------------------------------------- USART
void Usart::reset() { Periph::reset(); isr = 0xC0; tdr = rdr = 0; tx = rx = {}; idleLeft = 0; }
double Usart::baud() {
    const u32 brr = reg(0x0C);
    if (!brr) return 0;
    const double clk = m.rcc->kernelClock(*this);
    if (lp) return 256 * clk / brr;
    if (!(cr1() & 0x8000)) return clk / brr;
    const u32 d = (brr & 0xFFF0) | (brr & 7) << 1;
    return d ? 2 * clk / d : 0;
}
Usart::Frame Usart::frame(u16 data) {
    static const double stops[] = {1, 0.5, 2, 1.5};
    Frame f;
    f.on = true; f.data = data;
    const int n = wordBits();
    u32 w = data & ((1u << n) - 1);
    if (cr1() & 0x400) {                                             // 硬體產生同位位元
        w &= (1u << (n - 1)) - 1;
        u32 x = w; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1;
        w |= ((x ^ (cr1() >> 9)) & 1) << (n - 1);
    }
    f.bits = w << 1; f.count = n + 1;                                // 位元 0 為起始位元
    f.bit = m.rcc->hclk / baud();
    f.total = f.left = std::max<u64>(1, u64(std::llround((n + 1 + stops[reg(4) >> 12 & 3]) * f.bit)));
    return f;
}
Level Usart::Frame::at(u64 e) const { const int i = int((double(e) + 0.5) / bit); return i >= count || (bits >> i & 1) ? Level::High : Level::Low; }
void Usart::begin(Frame& f, u16 data, int signal, u64 cyc) { f = frame(data); if (m.tracing()) m.traceSignal(this, signal, Level::Low, cyc); }
/// 送出框架經過時間 (from, to] 之間的位元邊緣
void Usart::emitEdges(const Frame& f, int signal, u64 from, u64 to, u64 cycAtFrom) {
    if (!m.tracing()) return;
    for (int i = std::max(1, int(double(from) / f.bit)); i <= f.count; i++) {
        const u64 t = u64(std::llround(i * f.bit));
        if (t > to) break;
        if (t > from) m.traceSignal(this, signal, i == f.count || (f.bits >> i & 1) ? Level::High : Level::Low, cycAtFrom + t - from);
    }
}
Level Usart::output(int signal) {
    if (signal == 0) return (cr1() & 9) != 9 ? Level::Z : tx.on ? tx.at(tx.total - tx.left) : Level::High;
    return rx.on ? rx.at(rx.total - rx.left) : Level::High;          // 終端機端的線路閒置為高
}
u32 Usart::read(u32 off, bool peek) {
    switch (off) {
    case 0x1C: return isr | (rx.on ? 1u << 16 : 0) | ((cr1() & 9) == 9 ? 1u << 21 : 0) | ((cr1() & 5) == 5 ? 1u << 22 : 0);
    case 0x20: return 0;
    case 0x24: if (!peek) isr &= ~0x20u; return rdr;
    case 0x28: return tdr;
    default: return reg(off);
    }
}
void Usart::write(u32 off, u32 val, u32 mask) {
    switch (off) {
    case 0x1C: case 0x24: return;
    case 0x20: isr &= ~(val & 0x5F); return;
    case 0x18: if (val & 8) isr &= ~0x20u; if (val & 16) isr |= 0x80; return;
    case 0x28:
        if ((cr1() & 9) != 9) { warn("-dis", name + " 尚未啟用傳送 (UE/TE) 就寫入 TDR,資料遺失"); return; }
        if (!(isr & 0x80)) warn("-ovw", name + " 在 TXE=0 時寫入 TDR,前一個位元組被覆蓋");
        tdr = val & 0x1FF; isr &= ~0xC0u;
        if (!tx.on) startTx(m.cycles);
        return;
    case 0x08: if ((val & 0xC0) && m.dmas.empty()) m.log("dma", "韌體啟用了 DMA 請求,但 DMA 尚未模擬"); break;
    }
    Periph::write(off, val, mask);
    if (off == 0 && !(cr1() & 1)) { isr = 0xC0; tx = rx = {}; idleLeft = 0; }
}
void Usart::startTx(u64 cyc) {
    if (!(baud() > 0)) { warn("-brr", name + " 的 BRR 為 0,無法傳送"); return; }
    isr |= 0x80; begin(tx, tdr, 0, cyc);
}
void Usart::tick(u64 n) {
    const u64 start = m.syncedAt - n;
    u64 t = n;
    while (tx.on && t >= tx.left) {
        const u64 e = tx.total - tx.left;
        emitEdges(tx, 0, e, tx.total, start + n - t);
        t -= tx.left;
        if (m.routed(this, 0)) { if (m.onUart) m.onUart(name, u8(tx.data & dataMask())); }
        else warn("-txpin", name + " 正在傳送,但沒有腳位設為該 USART 的 TX 複用功能,資料不會出現在線上");
        tx.on = false;
        if (!(isr & 0x80)) startTx(start + n - t); else isr |= 0x40;
    }
    if (tx.on) { const u64 e = tx.total - tx.left; emitEdges(tx, 0, e, e + t, start + n - t); tx.left -= t; }

    t = n;
    if (!rxOn()) return;
    while (t > 0) {
        if (!rx.on) {
            if (rxq.empty()) break;
            begin(rx, rxq.front(), 1, start + n - t); rxq.pop_front(); idleLeft = 0;
        }
        const u64 e = rx.total - rx.left;
        if (t < rx.left) { emitEdges(rx, 1, e, e + t, start + n - t); rx.left -= t; return; }
        emitEdges(rx, 1, e, rx.total, start + n - t);
        t -= rx.left;
        if (isr & 0x20) { isr |= 8; warn("-ore", name + " 接收溢位 (ORE):韌體來不及讀取 RDR,資料遺失"); }
        else if (m.routed(this, 1)) { rdr = u16(rx.data & dataMask()); isr |= 0x20; }
        else warn("-rxpin", name + " 收到資料,但沒有腳位設為該 USART 的 RX 複用功能");
        rx.on = false;
        if (rxq.empty()) idleLeft = frame(0).total;
    }
    if (idleLeft) { if (t >= idleLeft) { idleLeft = 0; isr |= 0x10; } else idleLeft -= t; }
}
u64 Usart::next() {
    u64 d = tx.on ? tx.left : Never;
    if (rxOn()) {
        if (rx.on) d = std::min(d, rx.left);
        else if (!rxq.empty()) d = 1;
        else if (idleLeft) d = std::min(d, idleLeft);
    }
    return d;
}
void Usart::irq(Irqs& q) {
    const u32 c = cr1();
    if ((isr & c & 0xD0) || ((c & 0x20) && (isr & 0x28)) || ((reg(8) & 1) && (isr & 0xE))) q.set(irqNo);
}

// ---------------------------------------------------------------- ADC
void Adc::reset() { Periph::reset(); reg(0x10) = 0x8000; reg(0x20) = 0xFFF; isr = dr = 0; left = cal = 0; seq.clear(); busy = waiting = false; }
u32 Adc::read(u32 off, bool peek) {
    if (off == 0) return isr;
    if (off != 0x40) return reg(off);
    if (!peek) { isr &= ~4u; if (waiting) { waiting = false; advance(); } }
    return dr;
}
double Adc::clk() { const u32 mode = reg(0x10) >> 30; return mode == 1 ? 2.0 * m.rcc->hclk / m.rcc->pclk[1] : mode == 2 ? 4.0 * m.rcc->hclk / m.rcc->pclk[1] : m.rcc->hclk / 14e6; }
void Adc::write(u32 off, u32 val, u32 mask) {
    val &= mask;
    if (off == 0) { isr &= ~val; return; }
    if (off != 8) { Periph::write(off, val, mask); return; }
    u32& cr = reg(8);
    if ((val >> 31) && !(cr & 1)) { cr |= 1u << 31; cal = u64(std::ceil(83 * clk())); }
    if ((val & 1) && !(cr >> 31)) { cr |= 1; isr |= 1; }
    if ((val & 16) && (cr & 4)) { cr &= ~4u; busy = waiting = false; seq.clear(); }
    if ((val & 2) && (cr & 1) && !(cr & 4)) cr &= ~1u;
    if (!(val & 4) || (cr & 4)) return;
    if (!(cr & 1)) { warn("-en", "ADC 尚未啟用 (ADEN=0) 就啟動轉換"); return; }
    if (reg(0x0C) & 0xC00) { warn("-ext", "ADC 的硬體觸發尚未支援"); return; }
    if (!reg(0x28)) { warn("-ch", "ADC 啟動轉換時沒有選擇任何通道 (CHSELR=0)"); return; }
    cr |= 4; begin();
}
void Adc::begin() {
    seq.clear(); busy = true;
    for (int i = 0; i < 18; i++) if (reg(0x28) >> i & 1) { if (reg(0x0C) & 4) seq.push_front(i); else seq.push_back(i); }
    arm();
}
void Adc::arm() {
    static const double smp[] = {1.5, 7.5, 13.5, 28.5, 41.5, 55.5, 71.5, 239.5}, conv[] = {12.5, 11.5, 9.5, 7.5};
    left = std::max<u64>(1, u64(std::floor((smp[reg(0x14) & 7] + conv[reg(0x0C) >> 3 & 3]) * clk() + 0.5)));
}
void Adc::advance() {
    if (!busy) return;
    if (!seq.empty()) { arm(); return; }
    isr |= 8;
    if (reg(0x0C) & 0x2000) begin(); else { busy = false; reg(8) &= ~4u; }
}
void Adc::tick(u64 n) {
    if (cal) { if (n >= cal) { cal = 0; reg(8) &= 0x7FFFFFFF; } else cal -= n; }
    while (busy && !waiting && n >= left) {
        n -= left;
        const u32 cfg = reg(0x0C), res = cfg >> 3 & 3;
        const int ch = seq.front(); seq.pop_front();
        if (ch < 16) checkPin(ch);
        u32 val = m.analog(1, ch) >> res * 2;
        if (cfg & 0x20) val = res == 3 ? val << 2 : val << (4 + res * 2);
        if (isr & 4) { isr |= 16; if (cfg & 0x1000) dr = val; } else dr = val;
        isr |= 6;
        if ((cfg & 0x4000) && (!seq.empty() || (cfg & 0x2000))) { waiting = true; return; }
        advance();
    }
    if (busy && !waiting) left -= n;
}
void Adc::checkPin(int ch) {
    const int port = ch < 8 ? 0 : ch < 10 ? 1 : 2, pin = ch < 8 ? ch : ch < 10 ? ch - 8 : ch - 10;
    if (m.gpio[size_t(port)]->mode(pin) != 3)
        warn("-pin" + std::to_string(ch), "ADC 轉換通道 " + std::to_string(ch) + ",但 P" + char('A' + port) + std::to_string(pin) + " 未設為類比模式");
}
u64 Adc::next() { return std::max<u64>(1, std::min(cal ? cal : Never, busy && !waiting ? left : Never)); }

// ---------------------------------------------------------------- IWDG / CRC
void Iwdg::reload() { left = ((reg(8) & 0xFFF) + 1.0) * (4u << std::min(6u, reg(4))) * m.rcc->hclk / lsi; }
void Iwdg::write(u32 off, u32 val, u32 mask) {
    if (off == 0) {
        const u32 k = val & 0xFFFF;
        unlocked = k == 0x5555;
        if (k == 0xCCCC && !on) { on = true; reload(); }
        if (k == 0xAAAA) reload();
    } else if (off != 0xC && unlocked) Periph::write(off, val, mask);
}
void Iwdg::tick(u64 n) { if (on && (left -= double(n)) <= 0) m.requestReset("IWDG", 29, "獨立看門狗逾時"); }
static u32 flip(u32 v, int n) { u32 o = 0; for (int i = 0; i < n; i++) if (v >> i & 1) o |= 1u << (n - 1 - i); return o; }
u32 Crc::result() { static const int w[] = {32, 16, 8, 7}; const int n = w[reg(8) >> 3 & 3]; const u32 v = n == 32 ? crc : crc & ((1u << n) - 1); return reg(8) & 0x80 ? flip(v, n) : v; }
void Crc::write(u32 off, u32 val, u32 mask) {
    if (off == 0 && prog) {
        static const int w[] = {32, 16, 8, 7};
        const int n = w[reg(8) >> 3 & 3], len = mask == ~0u ? 32 : mask == 0xFFFF ? 16 : 8, unit = std::min(len, 4 << (reg(8) >> 5 & 3));
        if (reg(8) >> 5 & 3) { u32 o = 0; for (int i = 0; i < len; i += unit) o |= flip(val >> i, unit) << i; val = o; }
        for (int i = len - 1; i >= 0; i--) { const u32 top = (crc >> (n - 1) ^ val >> i) & 1; crc = crc << 1 ^ (top ? reg(0x14) : 0); }
        return;
    }
    if (off == 0) {
        if (reg(8) & 0xE0) warn("-rev", "CRC 的位元反轉功能尚未支援");
        for (int i = (mask == ~0u ? 32 : mask == 0xFFFF ? 16 : 8) - 1; i >= 0; i--) { const u32 top = crc >> 31 ^ (val >> i & 1); crc = crc << 1 ^ (top ? 0x04C11DB7 : 0); }
        return;
    }
    Periph::write(off, val, mask);
    if (off == 8 && (val & 1)) { crc = reg(0x10); reg(8) &= ~1u; }
}

// ---------------------------------------------------------------- SysTick / NVIC / SCB
void Ppb::tick(u64 n) {
    if (!(ctrl & 1)) return;
    if (!(ctrl & 4)) { const u64 t = frac + n; n = t >> 3; frac = t & 7; }
    if (!load && !val) return;
    while (n > 0) {
        const u32 d = val ? val : load + 1;
        if (n < d) { val = d - u32(n); return; }
        n -= d; val = 0; flag = 1;
        if (ctrl & 2) m.cpu.setPending(exc::SysTick);
        if (!load) return;
        if (n > load + 1) n %= load + 1;
    }
}
u64 Ppb::next() {
    if ((ctrl & 3) != 3 || (!load && !val)) return Never;
    const u64 d = val ? val : load + 1;
    return ctrl & 4 ? d : std::max<u64>(1, d * 8 - frac);
}
u32 Ppb::read(u32 off, bool peek) {
    Cpu& c = m.cpu;
    const u32 words = u32(c.numExc - 16 + 31) / 32, bank = off >> 2 & 31, prioEnd = 0x400 + words * 32;
    auto bits = [&](const u8* a) { u32 w = 0; if (bank < words) for (u32 i = 0; i < 32 && 16 + bank * 32 + i < u32(Cpu::MaxExc); i++) if (a[16 + bank * 32 + i]) w |= 1u << i; return w; };
    if (off >= 0x400 && off < prioEnd) { u32 w = 0; for (u32 i = 0; i < 4 && 16 + off - 0x400 + i < u32(Cpu::MaxExc); i++) w |= u32(c.prio[16 + off - 0x400 + i]) << i * 8; return w; }
    if (off >= 0x100 && off < 0x380) return off >> 8 == 1 ? bits(c.enable) : off >> 8 == 2 ? bits(c.pend) : bits(c.active);
    if (c.v7 && off >= 0xD00) { if (off != 0xD04 && off != 0xD10) return readV7(off); }
    switch (off) {
    case 0x010: { const u32 x = ctrl | flag << 16; if (!peek) flag = 0; return x; }
    case 0x014: return load;
    case 0x018: return val;
    case 0x01C: return 0x40001770;
    case 0xD00: return 0x410CC200;
    case 0xD04: {
        u32 any = 0, vp = 0; int bp = 999;
        for (int i = 16; i < c.numExc; i++) any |= c.pend[i];
        for (int i = 2; i < c.numExc; i++) if (c.pend[i] && c.enable[i] && c.prio[i] < bp) { vp = u32(i); bp = c.prio[i]; }
        return u32(c.pend[2]) << 31 | u32(c.pend[14]) << 28 | u32(c.pend[15]) << 26 | any << 22 | vp << 12 | u32(c.ipsr);
    }
    case 0xD0C: return 0xFA050000;
    case 0xD10: return c.scr;
    case 0xD14: return 0x208;
    case 0xD1C: return u32(c.prio[11]) << 24;
    case 0xD20: return u32(c.prio[14]) << 16 | u32(c.prio[15]) << 24;
    default: return 0;
    }
}
void Ppb::write(u32 off, u32 x, u32 mask) {
    Cpu& c = m.cpu;
    x &= mask;
    const u32 words = u32(c.numExc - 16 + 31) / 32, bank = off >> 2 & 31;
    auto each = [&](auto f) { if (bank < words) for (int i = 0; i < 32; i++) if (x >> i & 1) if (const int n = 16 + int(bank) * 32 + i; n < c.numExc) f(n); };
    if (c.v7 && off >= 0xD00 && writeV7(off, x, mask)) { c.attention(); return; }
    if (off >= 0x400 && off < 0x400 + words * 32) { for (u32 i = 0; i < 4; i++) if (const u32 n = 16 + off - 0x400 + i; (mask >> i * 8 & 0xFF) && n < u32(Cpu::MaxExc)) c.prio[n] = int(x >> i * 8 & c.prioMask); }
    else if (off >= 0x100 && off < 0x300) {
        const int k = int(off >> 7);
        each([&](int i) { if (k == 2) c.enable[i] = 1; else if (k == 3) c.enable[i] = 0; else if (k == 4) c.setPending(i); else c.clearPending(i); });
    } else switch (off) {
    case 0x010: ctrl = x & 7; break;
    case 0x014: load = x & 0xFFFFFF; break;
    case 0x018: val = flag = 0; break;
    case 0xD04:
        if (x >> 31) c.setPending(exc::NMI);
        if (x & 1u << 28) c.setPending(exc::PendSV);
        if (x & 1u << 27) c.clearPending(exc::PendSV);
        if (x & 1u << 26) c.setPending(exc::SysTick);
        if (x & 1u << 25) c.clearPending(exc::SysTick);
        break;
    case 0xD0C: if (x >> 16 == 0x05FA && (x & 4)) m.requestReset("SYSRESETREQ", 28, "韌體呼叫 NVIC_SystemReset"); break;
    case 0xD10: c.scr = x & 0x16; if (x & 4) m.log("deep", "SLEEPDEEP (Stop/Standby) 以一般 Sleep 模擬,時脈不會停止"); break;
    case 0xD1C: if (mask >> 24) c.prio[11] = x >> 24 & 0xC0; break;
    case 0xD20: if (mask >> 16 & 0xFF) c.prio[14] = x >> 16 & 0xC0; if (mask >> 24) c.prio[15] = x >> 24 & 0xC0; break;
    }
    c.attention();
}

u32 Ppb::readV7(u32 off) {
    Cpu& c = m.cpu;
    const bool m7 = c.core == Core::M7;
    switch (off) {
    case 0xD00: return m7 ? 0x411FC271 : 0x410FC241;
    case 0xD08: return c.vtor;
    case 0xD0C: return 0xFA050000 | c.prigroup << 8;
    case 0xD14: return c.ccr;
    case 0xD18: return u32(c.prio[4]) | u32(c.prio[5]) << 8 | u32(c.prio[6]) << 16;
    case 0xD1C: return u32(c.prio[11]) << 24;
    case 0xD20: return u32(c.prio[12]) | u32(c.prio[14]) << 16 | u32(c.prio[15]) << 24;
    case 0xD24: return c.active[4] | c.active[5] << 1 | c.active[6] << 3 | u32(c.active[11]) << 7 | u32(c.active[14]) << 10 | u32(c.active[15]) << 11
                     | u32(c.pend[11]) << 15 | u32(c.enable[4]) << 16 | u32(c.enable[5]) << 17 | u32(c.enable[6]) << 18;
    case 0xD28: return c.cfsrReg;
    case 0xD2C: return c.hfsr;
    case 0xD34: return c.mmfar;
    case 0xD38: return c.bfar;
    case 0xD88: return c.cpacr;
    case 0xD78: return m7 ? 0x09000003 : 0;
    case 0xD7C: return m7 ? 0x8303C003 : 0;
    case 0xD80: return m7 ? (ccsel & 1 ? 0xF007E009 : 0xF003E019) : 0;      // 4 KB I-cache 2-way / 4 KB D-cache 4-way
    case 0xD84: return ccsel;
    case 0xD90: return 0x800;                                                // MPU:8 區
    case 0xF34: return c.fpccr;
    case 0xF38: return c.fpcar;
    case 0xF3C: return c.fpdscr;
    case 0xF40: return 0x10110021;
    case 0xF44: return 0x11000011;
    case 0xF48: return m7 ? 0x40 : 0;
    default: return reg(off - 0xC00);
    }
}
bool Ppb::writeV7(u32 off, u32 x, u32 mask) {
    Cpu& c = m.cpu;
    auto set = [&](u32& r, u32 allow) { r = (r & ~(mask & allow)) | (x & allow); };
    auto pr = [&](int n, int sh) { if (mask >> sh & 0xFF) c.prio[n] = int(x >> sh & c.prioMask); };
    switch (off) {
    case 0xD08: set(c.vtor, 0xFFFFFF80); return true;
    case 0xD0C:
        if (x >> 16 != 0x05FA) return true;
        c.prigroup = x >> 8 & 7; c.prioChanged();
        if (x & 4) m.requestReset("SYSRESETREQ", 28, "韌體呼叫 NVIC_SystemReset");
        return true;
    case 0xD14: set(c.ccr, 0x3031A); return true;
    case 0xD18: pr(4, 0); pr(5, 8); pr(6, 16); return true;
    case 0xD1C: pr(11, 24); return true;
    case 0xD20: pr(12, 0); pr(14, 16); pr(15, 24); return true;
    case 0xD24: c.enable[4] = x >> 16 & 1; c.enable[5] = x >> 17 & 1; c.enable[6] = x >> 18 & 1; return true;
    case 0xD28: c.cfsrReg &= ~x; return true;
    case 0xD2C: c.hfsr &= ~x; return true;
    case 0xD34: set(c.mmfar, ~0u); return true;
    case 0xD38: set(c.bfar, ~0u); return true;
    case 0xD84: ccsel = x & 15; return true;
    case 0xD88: set(c.cpacr, 0x00F00000); return true;
    case 0xD94: if (x & 1) m.log("mpu", "韌體啟用了 MPU:設定會保留,但模擬器不檢查存取權限"); Periph::write(off - 0xC00, x, mask); return true;
    case 0xF00: if ((x & 0x1FF) < u32(c.numExc - 16)) c.setPending(16 + int(x & 0x1FF)); return true;
    case 0xF34: set(c.fpccr, 0xC0000000); return true;
    case 0xF38: set(c.fpcar, ~7u); return true;
    case 0xF3C: set(c.fpdscr, 0x07C00000); return true;
    case 0xD04: case 0xD10: return false;
    default: if (off < 0xF50) Periph::write(off - 0xC00, x, mask); return true;
    }
}
