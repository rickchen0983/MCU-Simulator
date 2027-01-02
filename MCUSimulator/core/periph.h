// 周邊模型。與網頁版 js/periph.js 行為一致,另外會輸出 PWM 與 UART 的逐位元波形。
#pragma once
#include "machine.h"
#include <array>
#include <deque>

struct Gate { int enReg = -1, bit = 0, rstReg = -1, bus = 1; };     // RCC 中的致能與重置位元;bus:0=AHB 1=APB1 2=APB2

class Periph {
public:
    Periph(Machine& m, std::string name, Gate g = {}) : m(m), name(std::move(name)), gate(g) {}
    virtual ~Periph() = default;
    Machine& m; std::string name; Gate gate; u32 base = 0;
    virtual void reset() { v.fill(0); for (auto [o, x] : resetValues) reg(o) = x; }
    std::map<u32, u32> resetValues;                                 // 重置後不為 0、但模型本身沒有用到的暫存器
    /// 讀取沒有副作用,且在下一個事件之前值不會改變(等待旗標的空轉迴圈才能快轉)
    virtual bool steady(u32) { return false; }
    virtual u32 read(u32 off, bool) { return reg(off); }            // 第二個參數 peek=true 時不得有副作用
    virtual void write(u32 off, u32 val, u32 mask) { reg(off) = (reg(off) & ~mask) | (val & mask); }
    virtual void tick(u64) {}                                       // 前進 n 個 HCLK 週期
    virtual u64 next() { return ~0ull; }                            // 距下一個需通知 CPU 的事件
    virtual void irq(Irqs&) {}
    virtual bool dmaReq(int) { return false; }                      // 目前是否提出 DMA 請求
    virtual void dmaAck(int) {}                                     // DMA 已服務一次請求
    virtual bool dmaEnd(int) { return false; }                      // 周邊控制傳輸長度 (PFCTRL) 時:剛才是最後一筆
    virtual bool timed() const { return false; }
    virtual bool running() { return next() != ~0ull; }              // 時間經過會改變狀態(即使沒有待通知的事件)
    virtual bool hasIrq() const { return false; }
    virtual Level output(int) { return Level::Z; }                  // 複用功能訊號目前的電位
    u32& reg(u32 off) { return v[off >> 2 & 255]; }
    bool live = false, marked = false; Irqs lines{};                // 由 Machine 維護:是否需要計時、已標記待更新、目前的中斷輸出
protected:
    std::array<u32, 256> v{};
    void warn(const std::string& key, const std::string& msg) { m.log(name + key, msg); }
};

class Stub : public Periph {
public:
    using Periph::Periph;
    bool steady(u32) override { return true; }
    u32 read(u32 off, bool peek) override { if (!peek) note(); return reg(off); }
    void write(u32 off, u32 val, u32 mask) override { note(); Periph::write(off, val, mask); }
private:
    void note() { warn("-stub", "韌體使用了尚未模擬的周邊 " + name + ",暫存器可讀寫但不會有任何動作"); }
};

/// 時脈樹的共同部分;暫存器細節由各系列的衍生類別處理
class Rcc : public Periph {
public:
    using Periph::Periph;
    double sysclk = 8e6; u32 hclk = 8000000; double pclk[3]{8e6, 8e6, 8e6}; u32 ahbDiv = 1, timDiv[3]{1, 1, 1}; std::string source = "HSI";
    u32 csrOff = 0x24;
    void setResetFlag(int bit, u32 old) { reg(csrOff) = (old & 0xFF000000) | 1u << 26 | 1u << bit; }
    bool enabled(const Gate& g) { return g.enReg < 0 || (reg(u32(g.enReg)) >> g.bit & 1); }
    virtual double kernelClock(const Periph& p) = 0;                // USART / I2C 的核心時脈
protected:
    void setDividers(u32 hpre, u32 ppre1, u32 ppre2);               // 由 CFGR 欄位計算 HCLK / PCLK 並通知機器
};
class RccF0 : public Rcc {
public:
    using Rcc::Rcc;
    void reset() override;
    void write(u32 off, u32 val, u32 mask) override;
    double kernelClock(const Periph& p) override;
private:
    void update();
};

class FlashIf : public Periph {
public:
    using Periph::Periph;
    virtual void program(u32 addr, u32 off, int size, u32 val) = 0; // 寫入 Flash 位址空間;不允許時丟出 Fault
};
class FlashF0 : public FlashIf {
public:
    using FlashIf::FlashIf;
    void reset() override;
    u32 read(u32 off, bool) override { return off == 4 || off == 8 ? 0 : reg(off); }
    void write(u32 off, u32 val, u32 mask) override;
    void irq(Irqs& q) override;
    bool hasIrq() const override { return true; }
    void program(u32 addr, u32 off, int size, u32 val) override;
private:
    int key = 0;
};

class Gpio : public Periph {
public:
    bool steady(u32) override { return true; }
    Gpio(Machine& m, std::string n, int index, Gate g, u32 moder = 0, u32 pupdr = 0, u32 speed = 0) : Periph(m, std::move(n), g), index(index), rModer(moder), rPupdr(pupdr), rSpeed(speed) { ext.fill(Level::Z); }
    const int index; std::array<Level, 16> ext;
    std::array<const PinFunction*, 16> fn{};                        // 各腳位目前生效的複用功能
    void resolve();
    void reset() override;
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    int mode(int p) { return reg(0) >> p * 2 & 3; }
    int resetMode(int p) const { return rModer >> p * 2 & 3; }      // 重置後的預設模式
    int af(int p) { return reg(p < 8 ? 0x20 : 0x24) >> (p & 7) * 4 & 15; }
    Level level(int p);
    void recalc();
private:
    u32 idr = 0; const u32 rModer, rPupdr, rSpeed;
};

class Syscfg : public Periph {
public:
    Syscfg(Machine& m, std::string n, Gate g, bool remap = true) : Periph(m, std::move(n), g), remap(remap) {}
    void reset() override { Periph::reset(); apply(); }
    void write(u32 off, u32 val, u32 mask) override { Periph::write(off, val, mask); if (!off) apply(); }
    int port(int line) { return reg(8 + u32(line >> 2) * 4) >> (line & 3) * 4 & 15; }
private:
    const bool remap;
    void apply() { if (remap) m.setLowAlias((reg(0) & 3) == 3 ? &m.sram : (reg(0) & 3) == 1 ? &m.sys : &m.flash); }
};

/// lines[i]:EXTI 線 i 的中斷編號;線 32 以上(L4)只有暫存器
class Exti : public Periph {
public:
    Exti(Machine& m, std::string n, std::vector<int> lines, u32 imr = 0x0F940000) : Periph(m, std::move(n)), lines(std::move(lines)), rImr(imr) {}
    void reset() override { Periph::reset(); reg(0) = rImr; }
    void line(int n) { if (reg(8) >> n & 1) trigger(1u << n); }     // 內部事件線(RTC 等)的上升緣
    void write(u32 off, u32 val, u32 mask) override;
    void edges(int port, u32 changed, u32 now);
    void irq(Irqs& q) override;
    bool hasIrq() const override { return true; }
private:
    const std::vector<int> lines; const u32 rImr;
    void trigger(u32 bits);
};

struct TimerCfg { int ch, irqUp, irqCc; bool moe = false, rcr = false, wide = false; };   // wide:32 位元計數器
class Timer : public Periph {
public:
    bool steady(u32 off) override { return off != 0x24; }
    Timer(Machine& m, std::string n, TimerCfg c, Gate g) : Periph(m, std::move(n), g), cfg(c) {}
    const TimerCfg cfg;
    void reset() override;
    u32 read(u32 off, bool) override { return off == 0x10 ? sr : off == 0x24 ? cnt : off == 0x14 ? 0 : reg(off); }
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override;
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    Level output(int ch) override { return levelAt(ch, cnt); }
    bool running() override { return cr1() & 1; }
    bool dmaReq(int s) override { return dreq >> s & 1; }
    void dmaAck(int s) override { dreq &= ~(1u << s); }
    double duty(int ch) { if (!running()) return output(ch) == Level::High; int n = 0; for (u32 i = 0; i < 64; i++) n += levelAt(ch, u32((u64(arr) + 1) * i / 64)) == Level::High; return n / 64.0; }
    std::function<void()> onUpdate;                                 // 更新事件(TRGO)
private:
    u32 dreq = 0; u32 top() const { return cfg.wide ? ~0u : 0xFFFF; }
    void emitEdges(int c, u32 count, u64 cyc);
    u32 cnt = 0, pscCnt = 0, psc = 0, arr = 0xFFFF, rep = 0, sr = 0; u64 frac = 0;
    u32 ccr[4]{}, ref[4]{};
    u32 cr1() { return reg(0); }
    bool down() { return (cr1() & 0x70) == 0x10; }
    u32 ccmr(int c) { return reg(c < 2 ? 0x18 : 0x1C) >> (c & 1) * 8 & 0xFF; }
    u32 ocMode(int c) { return ccmr(c) >> 4 & 7; }
    Level levelAt(int c, u32 count);
    void loadShadow(); void matched(int c); void overflow();
};

class Usart : public Periph {
public:
    bool steady(u32 off) override { return off != 0x24; }
    Usart(Machine& m, std::string n, int irqNo, Gate g, bool lp = false) : Periph(m, std::move(n), g), irqNo(irqNo), lp(lp) {}
    void reset() override;
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override;
    bool dmaReq(int s) override { return s ? (reg(8) & 0x40) && (isr & 0x20) : (reg(8) & 0x80) && (isr & 0x80) && (cr1() & 9) == 9; }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    Level output(int signal) override;
    double baud();
    UartFormat format() {                                           // 供邏輯分析儀自動解碼
        const int n = wordBits(); const bool p = cr1() & 0x400;
        return {baud(), p ? n - 1 : n, !p ? 'N' : cr1() & 0x200 ? 'O' : 'E'};
    }
    std::deque<u8> rxq;
private:
    struct Frame { bool on = false; u16 data = 0; u32 bits = 0; int count = 0; double bit = 0; u64 left = 0, total = 0; Level at(u64 elapsed) const; };
    const int irqNo; const bool lp;
    int wordBits() { return cr1() >> 28 & 1 ? 7 : cr1() & 0x1000 ? 9 : 8; }
    u32 isr = 0xC0; u16 tdr = 0, rdr = 0; u64 idleLeft = 0; Frame tx, rx;
    u32 cr1() { return reg(0); }
    u32 dataMask() { return wordBits() == 7 ? (cr1() & 0x400 ? 0x3F : 0x7F) : (cr1() & 0x400) && !(cr1() & 0x1000) ? 0x7F : 0xFF; }
    Frame frame(u16 data);
    void begin(Frame& f, u16 data, int signal, u64 cyc);
    void emitEdges(const Frame& f, int signal, u64 from, u64 to, u64 cycAtFrom);
    void startTx(u64 cyc);
    bool rxOn() { return (cr1() & 5) == 5 && baud() > 0; }
};

class Adc : public Periph {
public:
    using Periph::Periph;
    void reset() override;
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override { if (isr & reg(4) & 0x9F) q.set(12); }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
private:
    u32 isr = 0, dr = 0; u64 left = 0, cal = 0; std::deque<int> seq; bool busy = false, waiting = false;
    double clk(); void begin(); void arm(); void advance(); void checkPin(int ch);
};

class Iwdg : public Periph {
public:
    Iwdg(Machine& m, std::string n, double lsi = 40000) : Periph(m, std::move(n)), lsi(lsi) {}
    void reset() override { Periph::reset(); reg(8) = reg(0x10) = 0xFFF; on = unlocked = false; left = 0; }
    u32 read(u32 off, bool) override { return off ? reg(off) : 0; }
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override { return !on ? ~0ull : left < 1 ? 1 : u64(left + 0.999999); }
    bool timed() const override { return true; }
private:
    const double lsi; bool on = false, unlocked = false; double left = 0;
    void reload();
};

class Crc : public Periph {
public:
    Crc(Machine& m, std::string n, Gate g, bool prog = false) : Periph(m, std::move(n), g), prog(prog) {}   // prog:可設定多項式、長度與反轉
    void reset() override { Periph::reset(); reg(0x10) = crc = ~0u; reg(0x14) = 0x04C11DB7; }
    u32 read(u32 off, bool) override { return off ? reg(off) : prog ? result() : crc; }
    void write(u32 off, u32 val, u32 mask) override;
private:
    const bool prog; u32 crc = ~0u; u32 result();
};

class Dbgmcu : public Periph {
public:
    Dbgmcu(Machine& m, std::string n, u32 id) : Periph(m, std::move(n)), id(id) {}
    u32 read(u32 off, bool) override { return off ? reg(off) : id; }
private:
    u32 id;
};

/// DMA 控制器介面;v1(L4 通道)與 v2(F7 資料流)在 periph_stm32.h
class Dma : public Periph {
public:
    using Periph::Periph;
    bool active = false;                                            // 有任何通道等待周邊請求
    virtual void pump() = 0;                                        // 服務所有待處理的請求
};

/// SysTick / NVIC / SCB (0xE000E000)
class Ppb : public Periph {
public:
    using Periph::Periph;
    void reset() override { Periph::reset(); ccsel = 0; ctrl = load = val = flag = 0; frac = 0; }
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    bool timed() const override { return true; }
    bool running() override { return ctrl & 1; }
private:
    u32 ctrl = 0, load = 0, val = 0, flag = 0, ccsel = 0; u64 frac = 0;
    u32 readV7(u32 off); bool writeV7(u32 off, u32 x, u32 mask);
};
