// microSD 卡 (SDHC) 與 STM32F7 的 SDMMC 控制器。
#pragma once
#include "periph.h"
#include <filesystem>

/// 卡片內容放在記憶體中;韌體寫入不會改動電腦上的原始檔案
class SdCard {
public:
    /// path 為資料夾時製作含有其內容的 FAT32 卡片,為檔案時當成整張卡的映像檔。失敗時丟出 std::runtime_error
    static std::shared_ptr<SdCard> open(const std::filesystem::path& path);
    void save(const std::filesystem::path& path) const;
    std::vector<u8> disk;                                           // 長度為 512 KB 的倍數
    size_t files = 0;                                               // 由資料夾製作時的檔案數

    struct Reply { enum { None, Short, Long, NoCrc } kind = None; u32 r[4]{}; };
    void powerOn();                                                 // 剛插入
    Reply command(u32 cmd, u32 arg, u64 ps);
    bool sending() const { return state == Data && more; }
    bool receiving() const { return state == Rcv; }
    std::vector<u8> sendBlock();                                    // 讀取:下一個資料區塊
    void storeBlock(const std::vector<u8>& b, u64 ps);              // 寫入:收到一個資料區塊
    int width() const { return wide ? 4 : 1; }
    u32 maxHz() const { return fast ? 50000000 : 25000000; }
    bool identifying() const { return state < Stby; }
private:
    enum State { Idle, Ready, Ident, Stby, Tran, Data, Rcv, Prg, Dis } state = Idle;
    bool app = false, v2 = false, wide = false, fast = false, multi = false, more = false;
    u32 error = 0, lba = 0, eraseA = 0, eraseB = 0; u64 readyAt = 0, busyUntil = 0; std::vector<u8> special;
    u32 sectors() const { return u32(disk.size() / 512); }
    void program(u64 ps, u64 us) { state = Prg; busyUntil = ps + us * 1'000'000; }
};

class Sdmmc : public Periph {
public:
    Sdmmc(Machine& m, std::string n, Gate g, int irqNo) : Periph(m, std::move(n), g), irqNo(irqNo) {}
    std::shared_ptr<SdCard> card;
    void reset() override;
    bool steady(u32 off) override { return off == 0x34; }
    u32 read(u32 off, bool peek) override;
    void write(u32 off, u32 val, u32 mask) override;
    void tick(u64 n) override;
    u64 next() override;
    void irq(Irqs& q) override { if (status() & reg(0x3C)) q.set(irqNo); }
    bool timed() const override { return true; }
    bool hasIrq() const override { return true; }
    bool dmaReq(int) override { return (reg(0x2C) & 8) && (rx() ? !fifo.empty() : dp != Off && fifo.size() < 32 && moved < reg(0x28)); }
    bool dmaEnd(int) override { return moved >= reg(0x28); }
private:
    const int irqNo; u32 sta = 0; std::deque<u32> fifo;
    bool cmdOn = false; double cmdLeft = 0;                         // 時間單位皆為 SD 時脈
    enum { Off, WaitR, Recv, WaitS, Send, Crc } dp = Off;
    double left = 0, timeout = 0, gap = 0;                          // 下一個字 / 逾時 / 卡片送出下一區塊前的延遲
    u32 dcount = 0, blockLeft = 0, moved = 0; std::vector<u8> block; bool fresh = false;
    bool rx() { return reg(0x2C) & 2; }
    u32 blockSize() { return 1u << (reg(0x2C) >> 4 & 15); }
    int width() { static const int w[] = {1, 4, 8, 8}; return w[reg(4) >> 11 & 3]; }
    double cyclesPerClock(); double wordTime() { return 32.0 / width(); }
    std::array<u64, 4> ready{};                                     // POWER、CLKCR、CMD、DCTRL 可以再次寫入的時間 (HCLK 週期)
    bool tooSoon(u32 off, u32 val, u32 mask);
    u32 status(); bool wired(); void finishCommand(); void stop(u32 flag); void settle(); void step(); void advance(double t); void pump();
    double nextEvent(bool words);
};
