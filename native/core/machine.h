// 整機:匯流排、事件排程、腳位、除錯。與特定晶片無關;晶片由衍生類別組成(見 stm32f030.cpp)。
#pragma once
#include "loader.h"
#include "trace.h"
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <unordered_set>

class Periph; class Rcc; class Gpio; class Exti; class Syscfg; class Usart; class Timer; class Adc; class FlashIf; class Ppb; class Dma;

inline u32 loadLe(const u8* p, int size) {
    if (size == 4) { u32 v; std::memcpy(&v, p, 4); return v; }
    if (size == 2) { u16 v; std::memcpy(&v, p, 2); return v; }
    return *p;
}

struct Memory {
    u32 base = 0; std::vector<u8> data; std::vector<Insn> code;     // code:每個半字組的解碼快取(首次執行時才配置)
    std::string name; bool writable = true, enabled = true;
    u32 alias = ~0u;                                                // 第二個位址(F7 的 ITCM Flash)
    bool executed = false;                                          // 曾從這裡執行 → 寫入時要清快取
    void init(u32 b, u32 size, u8 fill) { base = b; data.assign(size, fill); code.clear(); executed = false; }
    u32 size() const { return u32(data.size()); }
};

struct LogEntry { bool error; std::string msg; int count; u64 ps; u32 pc; };
enum class Stop { None, Break, Watch, Fault, Lockup, Bkpt, Exit, Until };
struct StopReason { Stop kind = Stop::None; std::string text; explicit operator bool() const { return kind != Stop::None; } };
struct Watchpoint { u32 addr, size; bool onRead, onWrite; };

/// 腳位複用功能:某腳位在某 AF 編號下連到哪個周邊訊號
/// signal — Timer:通道 0~3(CHxN 為 4~6);USART:0=TX 1=RX;SPI:0=MOSI 1=MISO 2=SCK 3=NSS;I2C:0=SCL 1=SDA
struct PinFunction { int port, pin, af; Periph* periph; int signal; };

struct Irqs { std::array<u32, 4> w{}; void set(int n) { w[size_t(n >> 5)] |= 1u << (n & 31); } };

/// 類比輸入腳位與其對應的 ADC 通道
struct AnalogInput { std::string name; int port, pin; std::vector<std::pair<int, int>> channels; double volts = 0; };

/// 板上接在腳位上的外部裝置(SPI 從裝置、I2C 從裝置)
struct SpiDevice { Periph* bus = nullptr; int csPort, csPin; bool selected = false; virtual ~SpiDevice() = default; virtual void select(bool) {} virtual u32 transfer(u32 tx, int bits) = 0; virtual void reset() {} };
struct I2cDevice { int address; virtual ~I2cDevice() = default; virtual void start(bool read) = 0; virtual bool write(u8 v) = 0; virtual u8 read() = 0; virtual void reset() {} };
/// 晶片事實表(core/gen,由 tools/gen_chips.py 產生)的型別
struct PeriphFact { const char* name; u32 base; int enReg, enBit, rstReg; };
struct IrqFact { const char* name; int n; };
struct PinFact { u8 port, pin, af; const char* periph; u8 signal; };
struct DmaFact { u8 ctrl, ch, req; const char* periph; u8 signal; };
struct AdcFact { u8 adc, ch, port, pin; };
struct ChipFacts { std::vector<PeriphFact> periphs; std::vector<IrqFact> irqs; std::vector<PinFact> pins; std::vector<DmaFact> dmas; std::vector<AdcFact> adcs; };

class Machine {
public:
    Machine();
    virtual ~Machine();

    // ---- 晶片組成(由衍生類別填入) ----
    std::string chipName, boardId, boardName;
    Memory flash, sram, sys;
    std::vector<std::unique_ptr<Memory>> extra;                     // 其餘記憶體(SRAM2、ITCM、SDRAM、QSPI…)
    bool bitBand = false; u32 periphEnd = 0x40018000;
    std::vector<Dma*> dmas;
    std::vector<std::unique_ptr<SpiDevice>> spiDevices;
    struct I2cSlot { Periph* bus; std::unique_ptr<I2cDevice> dev; };
    std::vector<I2cSlot> i2cDevices;
    std::vector<AnalogInput> analogInputs;
    double vref = 3.3; double dac[2]{-1, -1};                       // dac:輸出中的電壓,負值 = 未啟用
    u32 flashPage = 1024, maxHz = 0, zeroWaitHz = 0;
    std::vector<std::unique_ptr<Periph>> periphs;
    std::vector<PinFunction> pinFunctions;
    std::vector<Gpio*> gpio;                                        // 索引 = 埠 (A=0);沒有的埠為 nullptr
    std::vector<Usart*> usarts; std::vector<Timer*> timers;
    Rcc* rcc = nullptr; Exti* exti = nullptr; Syscfg* syscfg = nullptr; FlashIf* flashCtl = nullptr; Ppb* ppb = nullptr;
    Cpu cpu{*this};

    // ---- 外部事件回呼 ----
    std::function<void(const std::string& usart, u8 byte)> onUart;
    std::function<void(const std::string& text)> onSemihost;
    std::function<void(const LogEntry&)> onLog;

    // ---- 控制 ----
    void load(const std::vector<Segment>& segs);
    void reset();
    StopReason run(u64 budget, const std::function<bool(u32)>& until = nullptr, bool cont = false);
    StopReason runUntilPs(u64 ps, bool cont = true);
    StopReason stepOne();
    // ---- 外部除錯器(Keil) ----
    StopReason debugStep();                                         // 單步,但不進入新的中斷
    void patch(u32 addr, const u8* p, u32 len, bool erase = false); // 燒錄:直接改寫記憶體(含 Flash);erase = 先抹除所在的頁。超出範圍時丟出例外
    bool debugWrite(u32 addr, const u8* p, u32 len, u32& errAddr);  // 除錯器寫入:記憶體直接改寫,周邊照匯流排寫入
    u32 watchAddr = 0;                                              // 最近一次觸發的監看點
    std::unordered_set<u32> breakpoints;
    std::vector<Watchpoint> watchpoints;
    bool haltOnFault = true;
    int exitCode = 0;
    std::map<std::string, LogEntry> logs;
    std::vector<std::string> resets;

    // ---- 匯流排 ----
    u32 read(u32 a, int size) {
        if (watchpoints.empty() && !(a & u32(size - 1))) {
            if (const u32 o = a - sram.base; o < sram.size()) return loadLe(&sram.data[o], size);
            if (const u32 o = a - flash.base; o < flash.size()) return loadLe(&flash.data[o], size);
            if (hot) if (const u32 o = a - hotBase; o < hotSize) return loadLe(&hot->data[o], size);
        }
        return readSlow(a, size);
    }
    void write(u32 a, int size, u32 val) {
        const u32 o = a - sram.base;
        if (watchpoints.empty() && !(a & u32(size - 1)) && o < sram.size()) writeRam(sram, o, size, val);
        else if (const u32 h = a - hotBase; hot && hot->writable && watchpoints.empty() && !(a & u32(size - 1)) && h < hotSize) writeRam(*hot, h, size, val);
        else writeSlow(a, size, val);
    }
    const Insn& fetch(u32 pc) {
        const u32 off = pc - codeBase;
        if (off < codeSize) { const Insn& i = codeMem->code[off >> 1]; if (i.op) return i; }
        return fetchSlow(pc);
    }
    bool peek(u32 addr, int size, u32& out);                        // 無副作用
    void setLowAlias(Memory* m) { low = m; codeSize = 0; }
    void memoryChanged() { codeSize = 0; hot = nullptr; hotSize = 0; }   // 記憶體區啟用或停用後呼叫
    Memory* region(u32 addr, u32& off);
    const u8* span(u32 addr, u32 len);                              // 一段連續記憶體;不存在時為 nullptr
    u32 busRead(u32 a, int size);                                   // DMA 等匯流排主控使用;錯誤時丟出 Fault
    void busWrite(u32 a, int size, u32 v);
    int accessSize = 4;                                             // 目前周邊存取的寬度 (bytes)
    Memory* addMemory(const std::string& name, u32 base, u32 size, u8 fill = 0, bool writable = true, bool enabled = true);
    Periph* find(const std::string& name) const;
    void pinEdges(int port, u32 changed, u32 now);                  // GPIO 輸入電位變化
    void eraseFlash(u32 addr, u32 len);

    // ---- 時間:cycles 為絕對 HCLK 週期 ----
    u64 cycles = 0, limit = 0, syncedAt = 0;
    u64 psAt(u64 cyc) const;
    u64 nowPs() const { return psAt(cycles); }
    void clockChanged();
    void mark(Periph* p);                                           // 周邊狀態可能已改變,下次更新時重新計算中斷與事件
    void markAll();

    // ---- 腳位與邏輯分析儀 ----
    const PinFunction* function(int port, int pin) const;           // 目前設定的複用功能
    Level pinLevel(int port, int pin) const;
    void setPin(int port, int pin, Level ext);
    void sendUart(Usart& u, const std::vector<u8>& bytes);
    bool routed(const Periph* p, int signal) const;
    std::vector<TraceChannel> trace;
    size_t traceLimit = 20'000'000; bool traceTruncated = false;
    void probe(int port, int pin);                                  // 接上探針,從現在開始記錄
    void unprobe(int port, int pin);
    const TraceChannel* channel(int port, int pin) const;
    u32 traceGeneration = 0;                                        // 記錄被清空時遞增,供解碼快取判斷
    void clearTrace();
    void tracePins();                                               // 以目前電位更新所有探針
    void traceSignal(const Periph* p, int signal, Level l, u64 cyc);
    bool tracing() const { return !trace.empty(); }
    static bool parsePin(const std::string& s, int& port, int& pin);

    // ---- 周邊使用 ----
    void log(const std::string& key, const std::string& msg, bool error = false);
    void stop(Stop k, const std::string& text) { if (!stopReason) { stopReason = {k, text}; limit = 0; } }
    void requestReset(const std::string& kind, int flagBit, const std::string& why);
    void peripheralReset(u32 reg, u32 val);
    int onBkpt(u32 imm, u32 pc);
    void onHardFault(const FaultInfo& f, int n);
    virtual u32 analog(int adc, int ch);                            // 12 位元 ADC 輸入值
    virtual void boardReset() {}
    virtual void timerTrigger(const std::string&) {}                // 計時器的 TRGO 更新事件
    void setAnalog(const std::string& name, double volts);          // 名稱(IN0)、通道編號或腳位(PA0)

protected:
    template <class T, class... A> T* add(u32 base, A&&... a) {
        auto p = std::make_unique<T>(*this, std::forward<A>(a)...);
        T* raw = p.get(); addPeriph(std::move(p), base); return raw;
    }
    void addPeriph(std::unique_ptr<Periph> p, u32 base);
    void addPages(Periph* p, u32 base, u32 size);                   // 周邊佔用超過 1 KB 時
    void finish();                                                  // 組成完成後呼叫

private:
    Memory* low = nullptr; Memory* codeMem = nullptr; u32 codeBase = 0, codeSize = 0;
    std::map<u32, Periph*> pages; u32 lastPage = ~0u; Periph* lastPeriph = nullptr;
    Memory* hot = nullptr; u32 hotBase = 0, hotSize = 0;
    std::vector<Periph*> timed, irqSources;
    Irqs irqLevel;
    u64 deadline = ~0ull, baseCyc = 0, basePs = 0, hz = 8000000;
    StopReason stopReason;
    struct { bool on = false; std::string kind, why; int bit = 0; } resetReq;

    Periph* pageOf(u32 a);
    void touch(Memory* m, u32 a, u32 off) { if (m != &sram && m != &flash) { hot = m; hotBase = a - off; hotSize = m->size(); } }
    const Insn& fetchSlow(u32 pc);
    u32 readSlow(u32 addr, int size);
    void writeRam(Memory& m, u32 off, int size, u32 val);
    Periph* findPeriph(u32 addr, bool isWrite);
    u32 readPeriph(u32 addr, int size);
    void writeSlow(u32 addr, int size, u32 val);
    void programFlash(u32 addr, u32 off, int size, u32 val);
    std::pair<Memory*, u32> place(u32 addr, u32 len);               // 載入位址所在的記憶體;不看是否啟用
    void checkWatch(u32 addr, u32 size, bool isWrite, u32 val);
    void warmReset(int flagBit);
    std::vector<Periph*> live, marks;
    void pumpDma();
    void sync(); void updateIrq(); void reschedule(); void poll(); void settle();
};

inline void Machine::writeRam(Memory& m, u32 off, int size, u32 val) {
    u8* p = &m.data[off];
    cpu.dirty |= loadLe(p, size) != (size == 4 ? val : val & ((1u << size * 8) - 1));
    if (size == 4) std::memcpy(p, &val, 4);
    else if (size == 2) { const u16 h = u16(val); std::memcpy(p, &h, 2); }
    else *p = u8(val);
    if (m.executed) { const u32 i = off >> 1; m.code[i].op = 0; if (i) m.code[i - 1].op = 0; if (size == 4) m.code[i + 1].op = 0; }
}

struct BoardInfo { const char* id; const char* name; const char* chip; };
const std::vector<BoardInfo>& boardList();
/// 建立開發板;名稱不明時丟出 std::runtime_error
std::unique_ptr<Machine> createMachine(const std::string& board);
/// 腳位複用功能的名稱,如 "SPI2 SCK"
std::string functionName(const PinFunction& f);
/// 腳位為高電位的時間比例 (0~1):PWM 輸出依計時器設定計算,其餘為目前電位
double pinDuty(Machine& m, int port, int pin);
/// 由韌體的 CPU 架構、初始堆疊與載入位址推測適用的開發板;無法判斷時傳回空字串
std::string guessBoard(const Image& img);
