// 波形顯示:縮放、平移、游標量測、UART / I2C / SPI 解碼。
#pragma once
#include "simulator.h"
#include "realla.h"
#include <QWidget>

class LogicView : public QWidget {
    Q_OBJECT
public:
    // ---- 來源:模擬器的探針,或實體邏輯分析儀(通道 0~7 = 機殼上的 CH1~CH8)----
    explicit LogicView(QWidget* parent = nullptr);
    void setSource(Simulator& s);                       // 使用前必須先指定其中一種
    void setSource(RealLa& l);
    bool real() const { return la != nullptr; }
    std::array<Probe, 8> laProbes;
    std::array<Probe, 8>& probes() { return sim ? sim->probes : laProbes; }
    const std::array<Probe, 8>& probes() const { return sim ? sim->probes : laProbes; }
    struct Source { double now; u64 safe; u32 generation; Machine* m; RealLa* la; const TraceChannel* channel(const PinId& p) const { return la ? &la->ch[size_t(p.pin)] : m->channel(p.port, p.pin); } };
    /// 在鎖定來源的情況下存取;safe 之前的邊緣才完整
    template <class F> auto with(F f) {
        if (la) { auto l = la->lock(); return f(Source{double(la->nowPs()), la->nowPs(), la->generation, nullptr, la}); }
        return sim->with([&](Machine& m) { return f(Source{double(m.nowPs()), m.psAt(m.syncedAt), m.traceGeneration, &m, nullptr}); });
    }
    void clearRecord() { if (la) la->clear(); else sim->with([](Machine& m) { m.clearTrace(); }); }
    double now() { return with([](const Source& s) { return s.now; }); }
    void channelsChanged() { for (auto& d : dec) d.gen = ~0u; busGen = ~0u; updateGeometry(); update(); }
    QSize sizeHint() const override { return {1000, 300}; }
    QSize minimumSizeHint() const override { return {400, std::max(160, Ruler + rows() * MinRow)}; }
    bool follow = true;
    /// 暫停顯示:只畫到 frozenPs 為止(-1 = 不暫停);模擬與記錄照常進行
    double frozenPs = -1;
    bool frozen() const { return frozenPs >= 0; }
    void freeze(bool on);
    void fit();
    void zoomTo(double fromPs, double toPs);
    double cursorPs(int k) const { return cursor[k]; }
    void clearCursors() { cursor[0] = cursor[1] = -1; updateInfo(); update(); }
    static QString formatTime(double ps, double resolution = 0);   // resolution:需要分辨的最小時間差 (ps)
    const std::vector<UartByte>& decoded(int ch) const { return dec[size_t(ch)].d.out; }
    // ---- I2C / SPI:lines 為各訊號的通道編號(-1 = 未接),順序同 BusDecoder ----
    void setBus(const BusConfig& c, const std::array<int, 4>& lines);
    /// 依韌體的腳位設定找出 I2C / SPI 訊號所在的通道;SPI 一併讀出目前的模式
    void guessBus(BusConfig& c, std::array<int, 4>& lines);
    const BusDecoder& bus() const { return dec2; }
    void feedBus(const Source& s);
    static QString protoName(BusConfig::Proto p);
    static QStringList lineNames(BusConfig::Proto p);
    /// 一個事件的文字,由長到短;空的代表不顯示
    static QStringList eventText(const BusConfig& c, const BusEvent& e, int lane);
    static QString frameText(const BusDecoder& d, const BusFrame& f);
signals:
    void info(const QString& text);
    void followChanged(bool on);
protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void leaveEvent(QEvent*) override { hover = {-1, -1}; update(); }
private:
    struct Decoder { UartDecoder d; u32 gen = ~0u; bool on = false; };
    Simulator* sim = nullptr; RealLa* la = nullptr;      // 兩者擇一
    std::array<Decoder, Simulator::Channels> dec;
    BusDecoder dec2; std::array<int, 4> busLines{-1, -1, -1, -1}; u32 busGen = ~0u;
    int lanes() const { return dec2.cfg.proto == BusConfig::None ? 0 : dec2.cfg.proto == BusConfig::Spi ? 2 : 1; }
    bool busReady(const std::array<bool, 4>& on) const;
    void paintBus(QPainter& p, int y, int rh);
    double left = 0, psPerPx = 2e9;                     // 預設約 2 ms/px
    double cursor[2] = {-1, -1};
    QPointF hover{-1, -1}; QPoint pressAt; double pressLeft = 0; bool panning = false; Qt::KeyboardModifiers pressMods;
    static constexpr int Gutter = 150, Ruler = 24;
    static constexpr int MinRow = 21;
    int rows() const;                                   // 通道列 + 協定解析列
    int rowHeight() const;
    int rowAt(int y) const;
    double timeAt(double x) const { return left + (x - Gutter) * psPerPx; }
    double xAt(double ps) const { return Gutter + (ps - left) / psPerPx; }
    double snap(double ps, int row);
    void setFollow(bool on) { if (follow != on) { follow = on; emit followChanged(on); } }
    void updateInfo();
};
