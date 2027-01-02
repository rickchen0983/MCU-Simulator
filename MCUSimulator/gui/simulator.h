// 在背景執行緒執行模擬器,並管理邏輯分析儀的接線。
#pragma once
#include "loader.h"
#include "periph.h"
#include "sdcard.h"
#include <QColor>
#include <QObject>
#include <QString>
#include <array>
#include <map>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

struct PinId { int port, pin; bool operator==(const PinId&) const = default; QString name() const { return port < 0 ? QStringLiteral("LA CH%1").arg(pin + 1) : QStringLiteral("P%1%2").arg(QChar('A' + port)).arg(pin); } };

struct Probe {
    std::optional<PinId> pin;
    enum Decode { Auto, Off, Manual } decode = Auto;
    UartFormat format;                                  // decode == Manual 時使用
};

class Simulator : public QObject {
    Q_OBJECT
public:
    static constexpr int Channels = 8;
    explicit Simulator(QObject* parent = nullptr);
    ~Simulator() override;

    /// 在鎖定模擬器的情況下存取 Machine
    template <class F> auto with(F f) {
        waiters++;
        std::unique_lock l(mtx);
        waiters--;
        return f(*m);
    }
    bool isRunning() const { return running; }
    const std::string& board() const { return boardId; }
    void setBoard(const std::string& id);                       // 換板後須重新載入韌體
    /// 傳回韌體適用的板子(與載入前的板子相同或無法判斷時為空字串);keepBoard 為 false 時自動換板。失敗時丟出例外
    std::string load(const QByteArray& data, const QString& name, bool keepBoard);
    bool loaded() const { return hasFirmware; }
    void start(); void pause(); void step(); void reset();
    // ---- Keil 除錯 ----
    bool debugged() const { return dbg; }
    void setDebugged(bool on);                                  // 結束時清除中斷點
    void setLoaded() { hasFirmware = true; }                    // 韌體由除錯器寫入
    void halt();                                                // 停止,不視為使用者按下暫停
    void debugStep(u32 n);
    const StopReason& lastStop() const { return last; }         // 在 with() 內使用
    QString describe(const StopReason& r) const;
    void setSpeed(double s);                                    // 0 = 最快
    QByteArray takeUart();
    void saveCard(const std::filesystem::path& p) { with([&](Machine&) { if (card) card->save(p); }); }
    void insertCard(std::shared_ptr<SdCard> c);                 // 空指標表示退卡;換板後再換回時保留
    Image image;

    std::array<Probe, Channels> probes;
    void connectProbe(int ch, PinId pin);
    void disconnectProbe(int ch);
    int channelOf(PinId pin) const;
    int freeChannel() const;
    static QColor color(int ch);

signals:
    void stopped(const QString& reason, bool isError);
    void runningChanged(bool running);
    void probesChanged();
    void firmwareChanged();
    void boardChanged();
    void wasReset();

private:
    std::unique_ptr<Machine> m; std::string boardId;
    void attach();
    std::mutex mtx; std::condition_variable cv;
    std::atomic<int> waiters{0}; std::atomic<bool> running{false};
    bool quit = false, rebase = true, hasFirmware = false; double speed = 1;
    QByteArray uart; std::shared_ptr<SdCard> card;
    std::thread worker;
    void loop();
    void setRunning(bool r);
    bool dbg = false; StopReason last;
    std::map<std::string, std::array<Probe, Channels>> wiring;  // 其他板子的接線,換回該板時恢復
};
