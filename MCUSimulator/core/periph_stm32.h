// STM32L4 / F7 的周邊模型。SPI、I2C、QUADSPI、RTC、DAC、RNG 兩系列共用;RCC、FLASH、DMA、ADC 依系列區分。
#pragma once
#include "periph.h"

enum class Family { L4, F7 };

class RccL4 : public Rcc {
public:
    RccL4(Machine& m, std::string n) : Rcc(m, std::move(n)) { csrOff = 0x94; }
    void reset() override;
    void write(u32 off, u32 val, u32 mask) override;
    double kernelClock(const Periph& p) override;
private:
    double msi(), pllIn();
    double pllOut(u32 cfg, int field);                              // field:25=R, 21=Q
    void update();
};
class RccF7 : public Rcc {
public:
    RccF7(Machine& m, std::string n) : Rcc(m, std::move(n)) { csrOff = 0x74; }
    void reset() override;
    void write(u32 off, u32 val, u32 mask) override;
    double kernelClock(const Periph& p) override;
private:
    double vcoIn();
    void update();
};

class FlashL4 : public FlashIf {
public:
    using FlashIf::FlashIf;
    void reset() override;
    void write(u32 off, u32 val, u32 mask) override;
    void irq(Irqs& q) override { if ((reg(0x14) & 1u << 24 && reg(0x10) & 1) || (reg(0x14) & 1u << 25 && reg(0x10) & 2)) q.set(4); }
    bool hasIrq() const override { return true; }
    void program(u32 addr, u32 off, int size, u32 val) override;
private:
    int key = 0, optKey = 0; u32 first = 0, firstOff = ~0u;
    void error(u32 bit, const std::string& why);
};
class FlashF7 : public FlashIf {
public:
    using FlashIf::FlashIf;
    void reset() override;
    void write(u32 off, u32 val, u32 mask) override;
    void irq(Irqs& q) override { if ((reg(0x10) & 1u << 24 && reg(0xC) & 1) || (reg(0x10) & 1u << 25 && reg(0xC) & 2)) q.set(4); }
    bool hasIrq() const override { return true; }
    void program(u32 addr, u32 off, int size, u32 val) override;
private:
    int key = 0, optKey = 0;
};

class Pwr : public Periph {
public:
    Pwr(Machine& m, std::string n, Gate g, Family f) : Periph(m, std::move(n), g), fam(f) {}
    void reset() override { Periph::reset(); if (fam == Family::L4) { reg(0) = 0x200; reg(8) = 0x8000; } else reg(0) = 0xC000; }
    u32 read(u32 off, bool) override {
        if (fam == Family::F7 && off == 4) return (reg(4) & 0x300) | 1u << 14 | (reg(0) & 0x30000);
        if (fam == Family::L4 && (off == 0x10 || off == 0x14)) return 0;
        return reg(off);
    }
private:
    const Family fam;
};

// ---------------------------------------------------------------- DMA
class DmaCtl : public Dma {
public:
    bool steady(u32 off) override { return off == 0 || (fam == Family::F7 && off == 4); }
    DmaCtl(Machine& m, std::string n, Gate g, Family f, int index, std::vector<int> irqs) : Dma(m, std::move(n), g), fam(f), index(index), irqs(std::move(irqs)) {}
    void reset() override;
    u32 read(u32 off, bool) override;
    void write(u32 off, u32 val, u32 mask) override;
    void pump() override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override;
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    std::vector<DmaFact> requests; std::function<Periph*(const char*)> lookup;      // 由晶片設定
private:
    struct Ch { u32 cr = 0, ndtr = 0, par = 0, mar = 0, mar1 = 0, fcr = 0x21, count = 0, done = 0, flags = 0; bool on = false, half = false; u64 left = 0; std::vector<std::pair<Periph*, int>> src; };
    std::array<Ch, 8> ch; u32 csel = 0; const Family fam; const int index; const std::vector<int> irqs;
    // 統一的旗標:1=TC 2=HT 4=TE
    int count() const { return fam == Family::L4 ? 7 : 8; }
    bool m2m(const Ch& c) const { return fam == Family::L4 ? c.cr >> 14 & 1 : (c.cr >> 6 & 3) == 2; }
    bool flowed(const Ch& c) const { return fam == Family::F7 && (c.cr >> 5 & 1) && !m2m(c); }
    void start(int i); void resolve(int i); void item(Ch& c, u32 n); void finish(Ch& c); void fail(int i, const Fault& e);
    u32 flagBits(int i, u32 f) const;
};

// ---------------------------------------------------------------- SPI / I2C
class Spi : public Periph {
public:
    bool steady(u32 off) override { return off == 8 && !ovr; }
    Spi(Machine& m, std::string n, Gate g, int irqNo) : Periph(m, std::move(n), g), irqNo(irqNo) {}
    void reset() override;
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override { return f.on ? f.left : ~0ull; }
    void irq(Irqs& q) override { const u32 s = sr(), e = reg(4); if ((s & 2 && e & 0x80) || (s & 1 && e & 0x40) || (s & 0x40 && e & 0x20)) q.set(irqNo); }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    bool dmaReq(int s) override { return s ? (reg(4) & 1) && (sr() & 1) : (reg(4) & 2) && (sr() & 2); }
    Level output(int signal) override;
private:
    const int irqNo; std::deque<u8> txf, rxf; bool ovr = false; u32 held = 0;
    struct { bool on = false, rxOnly = false, txOnly = false, drive = false; u32 tx = 0, rx = 0; int bits = 8; double half = 1; u64 total = 0, left = 0; } f;
    u32 cr1() { return reg(0); }
    int bits() { return int(std::max(3u, reg(4) >> 8 & 15)) + 1; }
    u32 sr(); bool begin(u64 cyc); void emitEdges(u64 from, u64 to, u64 cyc);
    Level at(int signal, int h);
};

class I2c : public Periph {
public:
    bool steady(u32 off) override { return off == 0x18; }
    I2c(Machine& m, std::string n, Gate g, int ev, int er) : Periph(m, std::move(n), g), ev(ev), er(er) {}
    void reset() override { Periph::reset(); clear(); }
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override { return seg == Seg::None ? ~0ull : left; }
    void irq(Irqs& q) override;
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    bool dmaReq(int s) override { return s ? (reg(0) >> 15 & 1) && (isr & 4) : (reg(0) >> 14 & 1) && (isr & 2); }
    Level output(int signal) override { return reg(0) & 1 ? line[signal & 1] : Level::High; }
private:
    enum class Seg { None, Start, Addr, Tx, Rx, Stop };
    const int ev, er; u32 isr = 1; Seg seg = Seg::None; u32 shift = 0, count = 0, txd = 0, rxd = 0; u64 left = 0, total = 0, quarter = 1; int q = 0;
    bool reading = false, waitTx = false, waitRx = false, txValid = false; I2cDevice* dev = nullptr; Level line[2]{Level::High, Level::High};
    void clear(); void begin(Seg s, u64 cyc); void step(u64 cyc); void done(u64 cyc); void advance(u64 cyc);
    void set(int signal, bool v, u64 cyc);
};

// ---------------------------------------------------------------- 類比
/// 三個 ADC 共用一個 1 KB 區塊:單元 n 位於 n*0x100,共用暫存器位於 0x300
class AdcBlock : public Periph {
public:
    bool steady(u32 off) override { return off >= 0x300 || (off & 255) < 12; }
    AdcBlock(Machine& m, std::string n, Gate g, Family f) : Periph(m, std::move(n), g), fam(f) {}
    void reset() override;
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override;
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    bool dmaReq(int unit) override { return u[size_t(unit)].dreq; }
    void dmaAck(int unit) override { u[size_t(unit)].dreq = false; }
    void trigger(const std::string& timer);                         // 計時器 TRGO
private:
    struct Unit { u32 dr = 0; bool busy = false, armed = false, dreq = false; int rank = 0; u64 left = 0; };
    std::array<Unit, 3> u; const Family fam;
    u32& r(int n, u32 off) { return reg(u32(n) * 0x100 + off); }
    bool clocked(int n); int length(int n), channel(int n); void arm(int n); void start(int n); void finish(int n);
};

class Dac : public Periph {
public:
    Dac(Machine& m, std::string n, Gate g) : Periph(m, std::move(n), g) {}
    void reset() override { Periph::reset(); dreq = 0; tri[0] = tri[1] = 0; up[0] = up[1] = true; update(); }
    void write(u32 off, u32 val, u32 mask) override;
    bool dmaReq(int s) override { return dreq >> s & 1; }
    void dmaAck(int s) override { dreq &= ~(1u << s); }
    void trigger(const std::string& timer);
private:
    u32 dreq = 0, hold[2]{}, tri[2]{}; bool up[2]{true, true};
    void convert(int c); void update();
};

// ---------------------------------------------------------------- 其他
class Rng : public Periph {
public:
    using Periph::Periph;
    void reset() override { Periph::reset(); x = 0x2545F491; }
    u32 read(u32 off, bool peek) override { if (off == 4) return reg(0) >> 2 & 1; if (off == 8 && (reg(0) & 4)) { if (!peek) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; } return x; } return off == 8 ? 0 : reg(off); }
    void irq(Irqs& q) override { if ((reg(0) & 12) == 12) q.set(80); }
    bool hasIrq() const override { return true; }
private:
    u32 x = 1;
};

/// 日曆、鬧鐘 A/B、喚醒計時器與備份暫存器。備份網域不受系統重置影響
class Rtc : public Periph {
public:
    Rtc(Machine& m, std::string n, u32 bdcr, int lineAlarm, int lineWake) : Periph(m, std::move(n)), bdcr(bdcr), lineAlarm(lineAlarm), lineWake(lineWake) { power(); }
    void reset() override { if (m.cycles == 0) power(); }
    void power();
    u32 read(u32 off, bool) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    bool timed() const override { return true; }
    bool running() override { return clock() > 0; }
    double clock();                                                 // RTCCLK (Hz);未啟用時為 0
private:
    const u32 bdcr; const int lineAlarm, lineWake;
    double frac = 0; u32 isr = 7, pre = 0, ss = 255, wut = 0, wutPre = 0;
    u64 ticksToAlarm(); void second(); void alarms(); void subTick(); void wake();
};

class Nor;
class QuadSpi : public Periph {
public:
    bool steady(u32 off) override { return off == 8 && (poll || (!remain && fifo.empty())); }
    QuadSpi(Machine& m, std::string n, Gate g, int irqNo) : Periph(m, std::move(n), g), irqNo(irqNo) {}
    Nor* chip = nullptr;
    void reset() override;
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override { if (status() & 0x1F & reg(0) >> 16) q.set(irqNo); }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    bool dmaReq(int) override { return (reg(0) & 4) && (status() & 4); }
private:
    const int irqNo; u32 sr = 0; bool busy = false, poll = false, armed = false; u32 remain = 0; std::deque<u8> fifo; std::vector<u8> out; double credit = 0;
    u32 mode() { return reg(0x14) >> 26 & 3; }
    u32 status(); double perByte(); void start(); void done(); void abort();
};

/// 段式 LCD 控制器 (STM32L4)
class LcdGlass : public Periph {
public:
    LcdGlass(Machine& m, std::string n, Gate g, int irqNo) : Periph(m, std::move(n), g), irqNo(irqNo) {}
    void reset() override { Periph::reset(); shown.fill(0); flags = 0; }
    u32 read(u32 off, bool) override { return off == 8 ? 0x20 | flags | (reg(0) & 1) | (reg(0) & 1) << 4 : off == 12 ? 0 : reg(off); }
    void write(u32 off, u32 val, u32 mask) override;
    void irq(Irqs& q) override { if (flags & reg(4) & 8) q.set(irqNo); }
    bool hasIrq() const override { return true; }
    bool on() { return reg(0) & 1; }
    /// 第 d 位 (0~5) 的 14 段,位元順序與 ST BSP 的字型表相同:G B M E | F A C D | Q K COL P | H J DP N
    u16 digit(int d) const;
    int bars() const;                                               // 位元 0~3 = BAR0~3
    std::array<u32, 16> shown{};                                    // COMn 的段:[2n] = 0~31, [2n+1] = 32 以上
private:
    const int irqNo; u32 flags = 0;
};

class Fmc : public Periph {
public:
    Fmc(Machine& m, std::string n, Gate g, Memory* sdram) : Periph(m, std::move(n), g), sdram(sdram) {}
    void reset() override { Periph::reset(); stage = 0; if (sdram) { sdram->enabled = false; m.memoryChanged(); } }
    u32 read(u32 off, bool) override { return off == 0x158 ? 0 : reg(off); }
    void write(u32 off, u32 val, u32 mask) override;
private:
    Memory* sdram; int stage = 0;
};

/// LTDC 與 DMA2D 共用的像素格式 0~10:ARGB8888 RGB888 RGB565 ARGB1555 ARGB4444 L8 AL44 AL88 L4 A8 A4
u32 decodePixel(u32 fmt, const u8* p, u32 index, const u32* clut, u32 color);
constexpr u32 kPixelBits[] = {32, 24, 16, 16, 16, 8, 8, 16, 4, 8, 4};

class Ltdc : public Periph {
public:
    bool steady(u32 off) override { return off == 0x24 || off == 0x38; }
    Ltdc(Machine& m, std::string n, Gate g, int irqNo) : Periph(m, std::move(n), g), irqNo(irqNo) {}
    void reset() override;
    u32 read(u32 off, bool) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override { if (isr & reg(0x34) & 9) q.set(irqNo); if (isr & reg(0x34) & 6) q.set(irqNo + 1); }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    bool running() override { return on(); }
    bool on() { return reg(0x18) & 1; }
    void render(std::vector<u32>& px, int& w, int& h);              // 合成目前畫面 (0xFFRRGGBB)
private:
    const int irqNo; u32 isr = 0; double pos = 0; bool reload = false; std::array<std::array<u32, 256>, 2> clut{}; std::array<u32, 256> act{};
    double frame(); void activate() { act = v; }
};

class Dma2d : public Periph {
public:
    bool steady(u32 off) override { return off < 0x400; }
    Dma2d(Machine& m, std::string n, Gate g, int irqNo) : Periph(m, std::move(n), g), irqNo(irqNo) {}
    void reset() override { Periph::reset(); isr = 0; left = 0; }
    u32 read(u32 off, bool) override { return off >= 0x400 ? clut[off >> 11 & 1][off >> 2 & 255] : off == 4 ? isr : off == 8 ? 0 : reg(off); }
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override { if (left) { if (n >= left) { left = 0; reg(0) &= ~1u; isr |= 2; } else left -= n; } }
    u64 next() override { return left ? left : ~0ull; }
    void irq(Irqs& q) override { if (isr & reg(0) >> 8 & 0x3F) q.set(irqNo); }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
private:
    const int irqNo; u32 isr = 0; u64 left = 0; u32 clut[2][256]{};
    void run();
};

class Dwt : public Periph {
public:
    using Periph::Periph;
    u32 read(u32 off, bool) override { return off >= 0x400 ? 0 : off == 0 ? 0x40000000 | reg(0) : off == 4 ? (reg(0) & 1 ? u32(m.cycles) - offset : offset) : reg(off); }
    void write(u32 off, u32 val, u32 mask) override {
        if (off >= 0x400) return;                                   // LAR (0xFB0) 等 CoreSight 管理暫存器
        if (off == 4) { offset = reg(0) & 1 ? u32(m.cycles) - val : val; return; }
        if (off == 0 && ((val ^ reg(0)) & 1)) offset = u32(m.cycles) - offset;
        Periph::write(off, val, mask);
    }
    void reset() override { Periph::reset(); offset = 0; }
private:
    u32 offset = 0;                                                 // 計數中:起點週期;停止時:目前的值
};
/// FPB:只保留暫存器內容(中斷點由模擬器處理);M7 為第 2 版、8 組比較器
class Fpb : public Periph {
public:
    using Periph::Periph;
    u32 id = 0x260;
    u32 read(u32 off, bool) override { return off >= 0x400 ? 0 : off == 0 ? id | (reg(0) & 1) : reg(off); }
    void write(u32 off, u32 val, u32 mask) override {
        if (off >= 0x400 || (off == 0 && !(val & 2))) return;         // FP_CTRL 須同時寫入 KEY
        Periph::write(off, val, mask);
    }
};
/// ITM:模擬除錯器已開啟 SWO,stimulus port 0 的文字送到終端機
class Itm : public Periph {
public:
    using Periph::Periph;
    void reset() override { Periph::reset(); reg(0xE00 & 0x3FF) = 0; ter = 1; tcr = 1; }
    u32 read(u32 off, bool) override { return off < 0x80 ? 1 : off == 0xE00 ? ter : off == 0xE80 ? tcr : 0; }
    void write(u32 off, u32 val, u32 mask) override {
        if (off == 0xE00) ter = val; else if (off == 0xE80) tcr = val;
        else if (off == 0 && (ter & tcr & 1) && m.onUart) for (int i = 0; i < 4; i++) if (mask >> i * 8 & 0xFF) m.onUart("SWO", u8(val >> i * 8));
    }
private:
    u32 ter = 1, tcr = 1;
};
