// 邏輯分析儀:記錄腳位的每一個邊緣(皮秒時間戳),以及協定解碼與量測。
#pragma once
#include "cpu.h"
#include <array>
#include <ostream>

enum class Level : u8 { Low = 0, High = 1, Z = 2 };     // Z = 浮接或類比

struct Edge { u64 ps; Level level; };

struct TraceChannel {
    int port, pin;
    std::string name;
    std::vector<Edge> edges;                            // 第一筆為開始擷取時的電位
    void record(Level l, u64 ps);
    Level at(u64 ps) const;                             // 任意時間的電位
};

struct UartByte { u64 start, end; u16 value; bool framingError, parityError; };
struct UartFormat { double baud = 115200; int bits = 8; char parity = 'N'; bool invert = false; bool operator==(const UartFormat&) const = default; };
/// 可逐步餵入的 UART 解碼器:每次 feed() 只處理新增的邊緣
class UartDecoder {
public:
    explicit UartDecoder(UartFormat f = {}) : f(f) {}
    UartFormat f; std::vector<UartByte> out;
    void feed(const TraceChannel& ch, u64 endPs);
private:
    size_t next = 1; u64 busyUntil = 0;
};
std::vector<UartByte> decodeUart(const TraceChannel& ch, const UartFormat& f, u64 endPs);

// ---------------------------------------------------------------- 匯流排:I2C / SPI / CAN / I2S / 1-Wire
struct BusConfig {
    enum Proto { None, I2c, Spi, Can, I2s, OneWire } proto = None;
    int mode = 0, bits = 8; bool lsbFirst = false;      // SPI:mode = CPOL*2 + CPHA;I2S:mode 0 = 標準 (Philips)、1 = 靠左對齊
    double baud = 500000;                               // CAN
    bool operator==(const BusConfig&) const = default;
};
struct BusEvent {
    enum Kind : u8 { Start, Restart, Stop, Address, Data, Id, Dlc, Crc, Ack, Reset, Command, Error } kind;      // Id~Ack:CAN;Reset、Command:1-Wire
    u64 start, end;
    u32 value = 0, miso = 0;                            // Address:含 R/W 的 8 位元;SPI:value = MOSI;I2S:miso = 聲道 (0 左、1 右);CAN Id:miso = 遠端訊框;Error:1 = 位元填充、2 = CAN FD
    bool nack = false, hasMosi = true, hasMiso = false; // has*:該線有接且不是浮接
    int bits = 8;                                       // 少於設定值:CS 提早放開,資料不完整。CAN Id:11 或 29
    bool bad = false;                                   // CRC 不符
};
/// 一次傳輸在 BusDecoder::out 中的範圍:I2C 為 START 到 STOP / 重複 START,SPI 為一次 CS 選取(沒有 CS 時以停頓分段)
struct BusFrame { u64 start, end; size_t first, count; };
/// 可逐步餵入的匯流排解碼器。訊號順序 — I2C:SDA、SCL;SPI:SCK、MOSI、MISO、CS(後三者可省略);I2S:SCK、WS、SD;CAN:RX(收發器的邏輯端);1-Wire:DQ
class BusDecoder {
public:
    explicit BusDecoder(BusConfig c = {}) : cfg(c) {}
    BusConfig cfg; std::vector<BusEvent> out; std::vector<BusFrame> frames;
    void feed(const std::array<const TraceChannel*, 4>& ch, u64 endPs);     // 只處理 endPs 之前的邊緣
private:
    std::array<size_t, 4> next{1, 1, 1, 1}; std::array<Level, 4> lv{}; bool init = false;
    bool active = false, address = false, fresh = true; int n = 0; u32 a = 0, b = 0; bool drvA = false, drvB = false; u64 first = 0, last = 0, period = 0, busy = 0; bool ws = false;
    void emit(BusEvent e, bool open); void i2c(int line, Level old, u64 ps); void spi(int line, Level old, u64 ps); void word(int bits);
    void i2s(int line, Level old, u64 ps); void can(const TraceChannel& ch, u64 endPs); void oneWire(const TraceChannel& ch, u64 endPs);
};
/// 由最短的脈寬推測 CAN 鮑率(取最接近的標準值);資料不足時為 0
double guessCanBaud(const TraceChannel& ch);

/// 週期訊號量測;少於兩個上升緣時 cycles == 0
struct Measure { u64 cycles = 0; double freq = 0, duty = 0, minPeriod = 0, maxPeriod = 0; size_t edges = 0; double minHigh = 0, maxHigh = 0, minLow = 0, maxLow = 0; };     // 時間單位為秒
Measure measure(const TraceChannel& ch, u64 from = 0, u64 to = ~0ull);

void writeVcd(std::ostream& os, const std::vector<TraceChannel>& chs, u64 endPs);
void writeCsv(std::ostream& os, const std::vector<TraceChannel>& chs);
