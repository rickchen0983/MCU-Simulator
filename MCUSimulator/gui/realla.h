// 實體邏輯分析儀:Cypress FX2 (04B4:8613) 的 8 通道、最高 24 MHz 機型,使用 sigrok fx2lafw 韌體與 WinUSB 驅動。
#pragma once
#include "trace.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <array>
#include <atomic>
#include <mutex>
#include <thread>

class RealLa : public QObject {
    Q_OBJECT
public:
    static constexpr int Channels = 8;
    static constexpr size_t EdgeLimit = 12'000'000;             // 約 200 MB,達到後停止擷取
    /// 觸發:等到指定通道的邊緣才開始保留記錄
    struct Trigger { int ch = -1; enum Edge { Rise, Fall, Any } edge = Fall; double before = 0.01, after = 0; };     // ch = -1 不使用;秒;after = 0 直到手動停止
    struct Status { bool found = false, driver = false, firmware = false; QString where; };
    static Status status();
    static QStringList comPorts();                              // 例:「COM3 STMicroelectronics STLink Virtual COM Port」
    explicit RealLa(QObject* parent = nullptr);
    ~RealLa() override { stop(); }
    bool start(int hz, const Trigger& t);                                              // 清除舊記錄並在背景開始;裝置問題由 finished 回報
    void stop();
    bool capturing() const { return active; }
    void clear();
    void begin(int hz) { begin(hz, Trigger()); }
    void begin(int hz, const Trigger& t);                                              // 清空並設定取樣率(start 與測試使用)
    void ingest(const u8* p, size_t n);                         // 加入取樣值,每個位元組為 8 個通道
    void save(const QString& path); void open(const QString& path);      // 失敗時丟出 std::runtime_error
    // 以下在 lock() 期間存取
    std::unique_lock<std::mutex> lock() { return std::unique_lock(mtx); }
    std::array<TraceChannel, Channels> ch; u32 generation = 0;
    u64 nowPs() const { return loaded ? loaded : psAt(samples - origin); }
    bool armed = false;                                         // 等待觸發中
    double triggerPs = -1;
signals:
    void finished(const QString& error);                        // 空字串 = 使用者停止
private:
    std::mutex mtx; std::thread worker; std::atomic<bool> active{false}, quit{false};
    u64 samples = 0; int rate = 1'000'000; u8 last = 0; bool full = false, done = false; Trigger trig; u64 origin = 0, endAt = 0, loaded = 0;     // origin:時間 0 的取樣編號
    void prune(u64 from);
    u64 psAt(u64 n) const { return n / u64(rate) * 1'000'000'000'000ull + n % u64(rate) * 1'000'000'000'000ull / u64(rate); }
    QString run(int hz);
};
