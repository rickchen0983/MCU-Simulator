// 開發板上接在 SPI / I2C / QUADSPI 的晶片
#pragma once
#include "periph.h"

/// 8 位元暫存器位址的 I2C 裝置
struct RegI2c : I2cDevice {
    std::array<u8, 256> r{}; std::map<u8, u8> init; u8 ptr = 0; bool first = true; u8 incMask = 0xFF;
    RegI2c(int addr, std::map<u8, u8> init) : init(std::move(init)) { address = addr; reset(); }
    void reset() override { r.fill(0); for (auto [a, v] : init) r[a] = v; }
    void start(bool read) override { first = !read; }
    bool write(u8 v) override { if (first) { ptr = v; first = false; } else { r[ptr & incMask] = v; ptr++; } return true; }
    u8 read() override { return value(u8(ptr++ & incMask)); }
    virtual u8 value(u8 a) { return r[a]; }
};
/// 電容觸控 FT5336:座標由介面設定
struct Ft5336 : RegI2c {
    struct Point { int x, y; }; std::vector<Point> points;
    Ft5336() : RegI2c(0x70, {{0xA8, 0x51}}) {}
    u8 value(u8 a) override;
};
/// 16 位元暫存器的音訊編解碼器 WM8994
struct Wm8994 : I2cDevice {
    std::map<u16, u16> r; u16 ptr = 0; int n = 0; u8 hi = 0;
    Wm8994() { address = 0x34; reset(); }
    void reset() override { r.clear(); r[0] = 0x8994; }
    void start(bool) override { n = 0; }
    bool write(u8 v) override;
    u8 read() override;
};
/// 動作感測器(第一個位元組為暫存器位址,之後自動遞增)
struct MotionSpi : SpiDevice {
    std::array<u8, 128> r{}; std::map<u8, u8> init; int n = 0; u8 cmd = 0;
    MotionSpi(Periph* b, int port, int pin, std::map<u8, u8> i) : init(std::move(i)) { bus = b; csPort = port; csPin = pin; reset(); }
    void reset() override { r.fill(0); for (auto [a, v] : init) r[a] = v; }
    void select(bool) override { n = 0; }
    u32 transfer(u32 tx, int bits) override;
};
/// QUADSPI NOR Flash N25Q128A (16 MB)
class Nor {
public:
    Nor(Machine& m, Memory* mem) : mem(mem), m(m) {}
    Memory* mem;
    void reset() { wel = ext = false; busyUntil = 0; vcr = 0xFB; evcr = 0xFF; }
    std::vector<u8> read(u8 cmd, u32 addr, u32 len);
    void command(u8 cmd, u32 addr, const std::vector<u8>& data);
    u32 status(); u64 readyAt() const { return busyUntil; }
private:
    Machine& m; bool wel = false, ext = false; u64 busyUntil = 0; u8 vcr = 0xFB, evcr = 0xFF;
};
