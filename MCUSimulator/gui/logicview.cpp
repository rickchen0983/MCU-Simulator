#include "logicview.h"
#include "periph_stm32.h"
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>

LogicView::LogicView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
}
void LogicView::setSource(Simulator& s) {
    sim = &s;
    connect(sim, &Simulator::probesChanged, this, [this] { channelsChanged(); });
    channelsChanged();
}
void LogicView::setSource(RealLa& l) {
    la = &l;
    for (int i = 0; i < RealLa::Channels; i++) laProbes[size_t(i)].pin = PinId{-1, i};
    channelsChanged();
}
QString LogicView::formatTime(double ps, double res) {
    const double a = std::abs(ps);
    auto f = [&](double k, const char* u) { const int d = res > 0 ? std::clamp(int(std::ceil(std::log10(k / res) - 1e-9)), 0, 9) : a / k >= 100 ? 2 : 3; return QString::number(ps / k, 'f', d) + ' ' + QString::fromUtf8(u); };
    return a >= 1e12 ? f(1e12, "s") : a >= 1e9 ? f(1e9, "ms") : a >= 1e6 ? f(1e6, "µs") : f(1e3, "ns");
}
int LogicView::rows() const { int n = 0; for (const auto& p : probes()) n += p.pin.has_value(); return n ? n + lanes() : 0; }
int LogicView::rowHeight() const { const int n = rows(); return n ? std::clamp((height() - Ruler) / n, MinRow, 56) : 40; }
int LogicView::rowAt(int y) const {
    if (y < Ruler) return -1;
    int r = (y - Ruler) / rowHeight();
    for (int c = 0; c < Simulator::Channels; c++) if (probes()[size_t(c)].pin && r-- == 0) return c;
    return -1;
}
void LogicView::freeze(bool on) {
    if (on == frozen()) return;
    if (on) { const double end = now(); if (follow) left = end - (width() - Gutter - 40) * psPerPx; frozenPs = end; }
    else frozenPs = -1;
    setFollow(!on); update();
}
void LogicView::fit() {
    with([&](const Source& m) {
        u64 a = ~0ull, b = u64(frozen() ? frozenPs : m.now);
        for (const auto& p : probes()) if (p.pin) if (const auto* c = m.channel(*p.pin); c && !c->edges.empty()) a = std::min(a, c->edges.front().ps);
        if (a < b) { left = double(a); psPerPx = std::max(1.0, double(b - a) / std::max(1, width() - Gutter - 10)); }
    });
    setFollow(false); update();
}
void LogicView::zoomTo(double a, double b) { left = a; psPerPx = std::max(1.0, (b - a) / std::max(1, width() - Gutter)); setFollow(false); update(); }

void LogicView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QPalette& pal = palette();
    const QColor fg = pal.color(QPalette::Text), dim = pal.color(QPalette::Disabled, QPalette::Text); QColor grid = fg; grid.setAlpha(28);
    p.fillRect(rect(), pal.color(QPalette::Base));
    const int W = width(), rh = rowHeight();
    bool any = false; for (const auto& pr : probes()) any |= pr.pin.has_value();
    if (!any) { p.setPen(dim); p.drawText(rect(), Qt::AlignCenter, la ? "請在上方勾選要顯示的 LA 通道" : "在上方板子圖點選腳位,或從邏輯分析儀的通道拖曳到腳位,即可看到波形"); return; }

    with([&](const Source& m) {
        const double now = frozen() ? frozenPs : m.now;
        if (follow) left = now - (W - Gutter - 40) * psPerPx;
        // 時間軸
        double stepPs = std::pow(10, std::floor(std::log10(psPerPx * 90)));
        for (double k : {1., 2., 5., 10.}) if (stepPs * k >= psPerPx * 90) { stepPs *= k; break; }
        p.setClipRect(Gutter, 0, W - Gutter, height());
        for (double t = std::ceil(std::max(0.0, left) / stepPs) * stepPs; xAt(t) < W; t += stepPs) {
            p.setPen(grid); p.drawLine(QPointF(xAt(t), Ruler), QPointF(xAt(t), height()));
            p.setPen(dim); p.drawText(QPointF(xAt(t) + 4, Ruler - 8), t == 0 ? QStringLiteral("0") : formatTime(t, stepPs));
        }
        if (m.la && m.la->triggerPs >= 0) if (const double x = xAt(m.la->triggerPs); x >= Gutter && x < W) { p.setPen(QPen(QColor("#d9480f"), 1.5, Qt::DashLine)); p.drawLine(QPointF(x, 0), QPointF(x, height())); p.drawText(QPointF(x + 4, 11), "觸發"); }
        p.setClipping(false);
        int y = Ruler;
        for (int c = 0; c < Simulator::Channels; c++) {
            const auto& pr = probes()[size_t(c)];
            if (!pr.pin) continue;
            const TraceChannel* tc = m.channel(*pr.pin);
            const QColor col = Simulator::color(c);
            // 解碼設定:自動模式依腳位目前的 USART 設定
            Decoder& d = dec[size_t(c)];
            QString decName;
            UartFormat fmt = pr.format; bool on = pr.decode == Probe::Manual;
            if (pr.decode == Probe::Auto && m.m)
                if (const PinFunction* f = m.m->function(pr.pin->port, pr.pin->pin))
                    if (auto* u = dynamic_cast<Usart*>(f->periph); u && u->baud() > 0) { on = true; fmt = u->format(); }
            if (on) decName = QStringLiteral("UART %1 %2%3").arg(std::round(fmt.baud)).arg(fmt.bits).arg(QString(QChar(fmt.parity)) + "1");
            if (d.gen != m.generation || d.on != on || !(d.d.f == fmt)) { d.d = UartDecoder(fmt); d.gen = m.generation; d.on = on; }
            if (on && tc) d.d.feed(*tc, m.safe);

            p.setPen(grid); p.drawLine(0, y + rh, W, y + rh);
            p.fillRect(QRect(0, y + 4, 4, rh - 8), col);
            const bool tight = rh < 34;                          // 列太矮:解碼名稱縮短放在右側
            p.setPen(fg); QFont bf = font(); bf.setBold(true); p.setFont(bf);
            p.drawText(QRect(12, y, Gutter - 14, decName.isEmpty() || tight ? rh : rh / 2 + 2), Qt::AlignVCenter | Qt::AlignLeft, la ? pr.pin->name() : QStringLiteral("CH%1  %2").arg(c).arg(pr.pin->name()));
            p.setFont(font());
            if (!decName.isEmpty() && tight) { p.setPen(dim); p.drawText(QRect(12, y, Gutter - 20, rh), Qt::AlignVCenter | Qt::AlignRight, "UART"); }
            else if (!decName.isEmpty()) { p.setPen(dim); p.drawText(QRect(12, y + rh / 2 - 2, Gutter - 14, rh / 2), Qt::AlignVCenter | Qt::AlignLeft, decName); }
            if (!tc || tc->edges.empty()) { y += rh; continue; }

            p.setClipRect(Gutter, y, W - Gutter, rh);
            const auto& ed = tc->edges;
            const double hi = y + 6.5, lo = y + rh - (on ? rh * 0.42 : 6.5), mid = (hi + lo) / 2;
            auto yOf = [&](Level l) { return l == Level::High ? hi : l == Level::Low ? lo : mid; };
            size_t i = size_t(std::upper_bound(ed.begin(), ed.end(), std::max(0.0, left), [](double t, const Edge& e) { return t < double(e.ps); }) - ed.begin());
            Level lv = i ? ed[i - 1].level : Level::Z;
            double x = i ? Gutter : std::max<double>(Gutter, xAt(double(ed[0].ps)));
            if (!i) { lv = ed[0].level; i = 1; }
            const double xEnd = std::min<double>(W, xAt(now));
            QColor dense = col; dense.setAlpha(150);
            const QPen pen(col, 1.5), zpen(dim, 1, Qt::DashLine);
            auto h = [&](double to) { p.setPen(lv == Level::Z ? zpen : pen); p.drawLine(QPointF(x, yOf(lv)), QPointF(to, yOf(lv))); };
            while (x < xEnd) {
                const double nx = i < ed.size() ? xAt(double(ed[i].ps)) : 1e18;
                if (nx >= xEnd) { h(xEnd); break; }
                // 同一像素內的多個邊緣合併成實心方塊
                const auto same = std::upper_bound(ed.begin() + long(i), ed.end(), timeAt(std::floor(nx) + 1), [](double t, const Edge& e) { return t < double(e.ps); });
                const size_t j = size_t(same - ed.begin());
                h(nx);
                if (j - i > 1) { p.fillRect(QRectF(std::floor(nx), hi, 1.5, lo - hi), dense); lv = ed[j - 1].level; x = std::floor(nx) + 1; i = std::max(j, i + 1); }
                else { p.setPen(pen); p.drawLine(QPointF(nx, yOf(lv)), QPointF(nx, yOf(ed[i].level))); lv = ed[i].level; x = nx; i++; }
            }
            if (on) {                                            // 解碼結果
                const auto& out = d.d.out;
                auto it = std::lower_bound(out.begin(), out.end(), std::max(0.0, left), [](const UartByte& b, double t) { return double(b.end) < t; });
                double lastX = -1;
                for (; it != out.end() && xAt(double(it->start)) < xEnd; ++it) {
                    QRectF r(xAt(double(it->start)), lo + 4, double(it->end - it->start) / psPerPx, y + rh - lo - 7);
                    if (r.width() < 3) { if (r.left() - lastX < 1) continue; lastX = r.left(); r.setWidth(1); }
                    const bool bad = it->framingError || it->parityError;
                    QColor bg = bad ? QColor("#d03030") : col; bg.setAlpha(bad ? 200 : 70); p.fillRect(r, bg);
                    if (r.width() < 12) continue;
                    const QString hex = QStringLiteral("%1").arg(it->value, 2, 16, QChar('0')).toUpper();
                    const QString ch = it->value >= 33 && it->value < 127 ? QString(QChar(it->value)) : it->value == 32 ? "␠" : it->value == 13 ? "CR" : it->value == 10 ? "LF" : hex;
                    p.setPen(fg); p.drawText(r, Qt::AlignCenter, r.width() > 60 && ch != hex ? ch + "  0x" + hex : ch);
                }
            }
            p.setClipping(false);
            y += rh;
        }
        if (lanes()) { feedBus(m); paintBus(p, y, rh); }
    });
    // 游標
    for (int k = 0; k < 2; k++) {
        if (cursor[k] < 0) continue;
        const double x = xAt(cursor[k]); if (x < Gutter || x > W) continue;
        p.setPen(QPen(fg, 1, k ? Qt::DashLine : Qt::SolidLine)); p.drawLine(QPointF(x, 0), QPointF(x, height()));
        const QRectF tag(x + 1, height() - 18, 18, 17); p.fillRect(tag, fg); p.setPen(pal.color(QPalette::Base)); p.drawText(tag, Qt::AlignCenter, k ? "B" : "A");
    }
    if (hover.x() > Gutter) { QColor c = fg; c.setAlpha(70); p.setPen(c); p.drawLine(QPointF(hover.x(), Ruler), QPointF(hover.x(), height())); }
}

// ---------------------------------------------------------------- I2C / SPI
static QString hex(u32 v, int bits = 8) { return "0x" + QStringLiteral("%1").arg(v, (bits + 3) / 4, 16, QChar('0')).toUpper(); }
void LogicView::setBus(const BusConfig& c, const std::array<int, 4>& l) { busLines = l; dec2 = BusDecoder(c); busGen = ~0u; updateGeometry(); update(); }
void LogicView::feedBus(const Source& m) {
    if (!lanes()) return;
    std::array<const TraceChannel*, 4> ch{};
    for (size_t i = 0; i < 4; i++) if (busLines[i] >= 0 && probes()[size_t(busLines[i])].pin) { ch[i] = m.channel(*probes()[size_t(busLines[i])].pin); }
    if (busGen != m.generation) { dec2 = BusDecoder(dec2.cfg); busGen = m.generation; }
    if (busReady({ch[0] != nullptr, ch[1] != nullptr, ch[2] != nullptr, false})) dec2.feed(ch, m.safe);      // 周邊的邊緣到 syncedAt 為止才完整
}
QString LogicView::protoName(BusConfig::Proto p) { static const char* n[] = {"", "I2C", "SPI", "CAN", "I2S", "1-Wire"}; return n[p]; }
QStringList LogicView::lineNames(BusConfig::Proto p) {
    switch (p) { case BusConfig::I2c: return {"SDA", "SCL"}; case BusConfig::Spi: return {"SCK", "MOSI", "MISO", "CS"}; case BusConfig::Can: return {"RX"}; case BusConfig::I2s: return {"SCK", "WS", "SD"}; case BusConfig::OneWire: return {"DQ"}; default: return {}; }
}
bool LogicView::busReady(const std::array<bool, 4>& on) const {
    const auto p = dec2.cfg.proto; if (p == BusConfig::Spi) return on[0] && (on[1] || on[2]);
    for (qsizetype i = 0; i < lineNames(p).size(); i++) if (!on[size_t(i)]) return false;
    return p != BusConfig::None;
}
static QString romCommand(u32 v) { switch (v) { case 0x33: return "Read ROM"; case 0x55: return "Match ROM"; case 0xF0: return "Search ROM"; case 0xCC: return "Skip ROM"; case 0xEC: return "Alarm Search"; default: return "命令"; } }
QStringList LogicView::eventText(const BusConfig& c, const BusEvent& e, int lane) {
    if (c.proto == BusConfig::Spi && !(lane ? e.hasMiso : e.hasMosi)) return {};
    const QString v = hex(lane ? e.miso : e.value, c.proto == BusConfig::Spi || c.proto == BusConfig::I2s ? c.bits : 8);
    switch (e.kind) {
    case BusEvent::Address: { const QString a = hex(e.value >> 1), d = a + (e.value & 1 ? " 讀" : " 寫"); return {d + (e.nack ? " NACK" : " ACK"), d, a, a.mid(2)}; }
    case BusEvent::Id: { const QString i = hex(e.value, e.bits == 29 ? 32 : 12); return {"ID " + i + (e.miso ? " 遠端" : ""), i, i.mid(2)}; }
    case BusEvent::Dlc: return {QStringLiteral("長度 %1").arg(e.value), QString::number(e.value)};
    case BusEvent::Crc: return {"CRC " + hex(e.value, 16) + (e.bad ? " 錯誤" : ""), e.bad ? "CRC 錯誤" : "CRC"};
    case BusEvent::Ack: return {e.nack ? "無 ACK" : "ACK", e.nack ? "N" : "A"};
    case BusEvent::Reset: return {e.nack ? "重置 (沒有裝置回應)" : "重置 (裝置有回應)", "重置"};
    case BusEvent::Command: return {romCommand(e.value) + " " + v, v, v.mid(2)};
    case BusEvent::Error: return {e.value == 1 ? "位元填充錯誤" : "CAN FD(不支援)", "錯誤"};
    default: if (c.proto == BusConfig::I2c) return {v + (e.nack ? " NACK" : " ACK"), v, v.mid(2)}; if (c.proto == BusConfig::I2s) return {(e.miso ? "右 " : "左 ") + v, v, v.mid(2)}; return {v, v.mid(2)};
    }
}
void LogicView::guessBus(BusConfig& c, std::array<int, 4>& l) {
    l = {-1, -1, -1, -1};
    if (la) {                                                // 沒有韌體資訊:邊緣最多的是時脈,其餘依通道順序
        with([&](const Source& s) {
            std::vector<std::pair<size_t, int>> on; for (int n = 0; n < 8; n++) if (probes()[size_t(n)].pin) on.push_back({s.channel(*probes()[size_t(n)].pin)->edges.size(), n});
            const bool i2c = c.proto == BusConfig::I2c; const auto top = std::max_element(on.begin(), on.end(), [](auto& a, auto& b) { return a.first < b.first; });
            if (top == on.end()) return;
            const TraceChannel& busy = *s.channel(*probes()[size_t(top->second)].pin);
            if (c.proto == BusConfig::Can) { if (const double b = guessCanBaud(busy); b > 0) c.baud = b; }
            if (c.proto == BusConfig::Can || c.proto == BusConfig::OneWire) { l[0] = top->second; return; }
            if (c.proto == BusConfig::I2s) {                  // 時脈最多;WS 是其餘通道中最接近 50% 且週期穩定的
                l[0] = top->second; double best = 1e9;
                for (auto [e, n] : on) if (n != l[0]) { const auto& x = *s.channel(*probes()[size_t(n)].pin); const Measure m = measure(x, x.edges.size() > 20000 ? x.edges[x.edges.size() - 20000].ps : 0); const double score = m.cycles ? std::abs(m.duty - 0.5) + (m.maxPeriod - m.minPeriod) * m.freq : 1e6 + n; if (score < best) { best = score; l[1] = n; } }
                size_t most = 0; for (auto [e, n] : on) if (n != l[0] && n != l[1] && (l[2] < 0 || e > most)) { l[2] = n; most = e; }
                return;
            }
            const bool quiet = top->first < 2; const int clock = quiet && i2c && on.size() > 1 ? on[1].second : top->second; l[i2c ? 1 : 0] = clock;      // 還沒有訊號:CH1 = SDA、CH2 = SCL
            size_t k = i2c ? 0 : 1; for (auto [e, n] : on) if (n != clock && k < (i2c ? 1u : 4u) && (quiet || e > 1)) l[k++] = n;
        });
        return;
    }
    if (c.proto > BusConfig::Spi) { size_t k = 0; for (int n = 0; n < Simulator::Channels && k < size_t(lineNames(c.proto).size()); n++) if (probes()[size_t(n)].pin) l[k++] = n; return; }
    sim->with([&](Machine& m) {
        const bool i2c = c.proto == BusConfig::I2c;
        // 先看目前生效的複用功能;韌體還沒設定腳位時,改看這些腳位可以當什麼
        for (const bool live : {true, false}) {
            std::vector<std::pair<Periph*, std::array<int, 4>>> found;
            for (int n = 0; n < Simulator::Channels; n++) {
                const auto& pin = sim->probes[size_t(n)].pin; if (!pin) continue;
                for (const auto& f : m.pinFunctions) {
                    if (f.port != pin->port || f.pin != pin->pin || (live && m.function(f.port, f.pin) != &f)) continue;
                    if (i2c ? !dynamic_cast<I2c*>(f.periph) || f.signal > 1 : !dynamic_cast<Spi*>(f.periph) || f.signal > 3) continue;
                    auto it = std::find_if(found.begin(), found.end(), [&](const auto& x) { return x.first == f.periph; });
                    if (it == found.end()) it = found.insert(it, {f.periph, {-1, -1, -1, -1}});
                    static constexpr size_t spiLine[] = {1, 2, 0, 3};
                    it->second[i2c ? size_t(1 - f.signal) : spiLine[f.signal]] = n;
                }
            }
            for (auto& [p, x] : found) {
                if (x[0] < 0 || (x[1] < 0 && (i2c || x[2] < 0))) continue;
                l = x;
                if (!i2c) {
                    for (const auto& d : m.spiDevices) if (d->bus == p) if (const int n = sim->channelOf({d->csPort, d->csPin}); n >= 0) l[3] = n;
                    const u32 cr1 = p->read(0, true), ds = p->read(4, true) >> 8 & 15;
                    if (cr1 & 0x40) { c.mode = int((cr1 & 2) | (cr1 & 1)); c.lsbFirst = cr1 & 0x80; c.bits = int(std::max(3u, ds)) + 1; }
                }
                return;
            }
        }
        // 都不是硬體 I2C / SPI(例如以 GPIO 模擬):依序填入,由使用者調整
        size_t k = 0; for (int n = 0; n < Simulator::Channels && k < (i2c ? 2u : 4u); n++) if (sim->probes[size_t(n)].pin) l[k++] = n;
    });
}
QString LogicView::frameText(const BusDecoder& d, const BusFrame& f) {
    QString s, r; const size_t n = std::min<size_t>(f.count, 64); bool mosi = false, miso = false;
    if (d.cfg.proto > BusConfig::Spi) {
        QStringList t;
        for (size_t i = f.first; i < f.first + n; i++) {
            const BusEvent& e = d.out[i]; const QStringList x = eventText(d.cfg, e, 0);
            if (e.kind == BusEvent::Dlc) t << QStringLiteral("[%1]").arg(e.value); else if (e.kind == BusEvent::Crc) { if (e.bad) t << "CRC 錯誤"; } else t << (e.kind == BusEvent::Data && d.cfg.proto != BusConfig::I2s ? x.last() : x.first());
        }
        return t.join(' ') + (f.count > n ? QStringLiteral(" …(共 %1 筆)").arg(f.count) : QString());
    }
    for (size_t i = f.first; i < f.first + n; i++) {
        const BusEvent& e = d.out[i];
        if (e.kind == BusEvent::Address) s += QStringLiteral("%1 %2%3").arg(e.value & 1 ? "讀" : "寫", hex(e.value >> 1), e.nack ? "(無回應 NACK)" : ":");
        else if (e.kind == BusEvent::Data && d.cfg.proto == BusConfig::I2c) s += ' ' + hex(e.value).mid(2);
        else if (e.kind == BusEvent::Data) {
            mosi |= e.hasMosi; miso |= e.hasMiso; const QString cut = e.bits < d.cfg.bits ? "?" : "";
            s += (e.hasMosi ? hex(e.value, d.cfg.bits).mid(2) : "--") + cut + ' '; r += (e.hasMiso ? hex(e.miso, d.cfg.bits).mid(2) : "--") + cut + ' ';
        }
    }
    const QString more = f.count > n ? QStringLiteral(" …(共 %1 筆)").arg(f.count) : QString();
    if (d.cfg.proto == BusConfig::I2c) return s + more;
    return QStringList{mosi || !miso ? "MOSI " + s.trimmed() : QString(), miso ? "MISO " + r.trimmed() : QString()}.join(mosi && miso ? "   " : "") + more;
}
void LogicView::paintBus(QPainter& p, int y, int rh) {
    const QPalette& pal = palette(); const QColor fg = pal.color(QPalette::Text), dim = pal.color(QPalette::Disabled, QPalette::Text); QColor grid = fg; grid.setAlpha(28);
    const bool spi = dec2.cfg.proto == BusConfig::Spi, i2s = dec2.cfg.proto == BusConfig::I2s; const int W = width(); const QString name = protoName(dec2.cfg.proto);
    const bool ready = busReady({busLines[0] >= 0, busLines[1] >= 0, busLines[2] >= 0, false});
    for (int lane = 0; lane < lanes(); lane++, y += rh) {
        const int src = spi ? busLines[size_t(lane + 1)] : busLines[i2s ? 2 : 0];
        const QColor col = src >= 0 ? Simulator::color(src) : dim;
        p.setPen(grid); p.drawLine(0, y + rh, W, y + rh);
        p.setPen(fg); QFont bf = font(); bf.setBold(true); p.setFont(bf);
        p.drawText(QRect(12, y, Gutter - 14, rh), Qt::AlignVCenter | Qt::AlignLeft, spi ? lane ? "SPI MISO" : "SPI MOSI" : name); p.setFont(font());
        p.setClipRect(Gutter, y, W - Gutter, rh);
        if (!ready) { p.setPen(dim); p.drawText(QRect(Gutter + 10, y, W - Gutter, rh), Qt::AlignVCenter | Qt::AlignLeft, spi ? "請在上方指定 SCK,以及 MOSI 或 MISO 的通道" : "請在上方指定 " + lineNames(dec2.cfg.proto).join("、") + " 的通道"); p.setClipping(false); continue; }
        double lastX = -10; const auto& out = dec2.out;
        for (auto it = std::lower_bound(out.begin(), out.end(), std::max(0.0, left), [](const BusEvent& e, double t) { return double(e.end) < t; }); it != out.end() && xAt(double(it->start)) < W && !(frozen() && double(it->end) > frozenPs); ++it) {
            const double x = xAt(double(it->start)), w = xAt(double(it->end)) - x; const double top = y + 5, h = rh - 10;
            if (it->kind <= BusEvent::Stop) {
                if (x - lastX < 1) continue;
                lastX = x; const bool stop = it->kind == BusEvent::Stop;
                p.setPen(QPen(stop ? QColor("#d03030") : QColor("#2f9e44"), 2)); p.drawLine(QPointF(x, top), QPointF(x, top + h));
                // 旁邊放得下才標示文字
                const auto near = stop ? it + 1 : it; const double room = stop ? (near == out.end() ? 99 : xAt(double(near->start)) - x) : it == out.begin() ? 99 : x - xAt(double(std::prev(it)->end));
                const QString t = stop ? "P" : it->kind == BusEvent::Restart ? "Sr" : "S";
                if (room > 18) p.drawText(QRectF(stop ? x + 4 : x - 20, top, 16, h), Qt::AlignVCenter | (stop ? Qt::AlignLeft : Qt::AlignRight), t);
                continue;
            }
            const QStringList t = eventText(dec2.cfg, *it, lane); if (t.isEmpty()) continue;
            if (w < 3) { if (x - lastX < 1) continue; lastX = x; p.fillRect(QRectF(x, top, 1, h), col); continue; }
            const bool bad = (it->nack && it->kind == BusEvent::Address) || it->bad || (it->nack && (it->kind == BusEvent::Ack || it->kind == BusEvent::Reset)) || ((spi || i2s) && it->bits < dec2.cfg.bits);
            QColor bg = bad ? QColor("#d03030") : col; bg.setAlpha(bad ? 190 : it->kind != BusEvent::Data ? 130 : 70);
            const QRectF r(x + .5, top, w - 1, h); p.fillRect(r, bg); p.setPen(fg);
            for (const QString& s : t) if (p.fontMetrics().horizontalAdvance(s) + 4 <= r.width()) { p.drawText(r, Qt::AlignCenter, s); break; }
        }
        p.setClipping(false);
    }
}

double LogicView::snap(double ps, int c) {                        // 8 像素內吸附到最近的邊緣
    if (c < 0 || !probes()[size_t(c)].pin) return std::max(0.0, ps);
    return with([&](const Source& m) {
        const TraceChannel* t = m.channel(*probes()[size_t(c)].pin);
        if (!t || t->edges.size() < 2) return std::max(0.0, ps);
        auto it = std::lower_bound(t->edges.begin() + 1, t->edges.end(), ps, [](const Edge& e, double v) { return double(e.ps) < v; });
        double best = ps, dist = 8 * psPerPx;
        if (it != t->edges.end() && double(it->ps) - ps < dist) { best = double(it->ps); dist = best - ps; }
        if (it != t->edges.begin() + 1 && ps - double(std::prev(it)->ps) < dist) best = double(std::prev(it)->ps);
        return std::max(0.0, best);
    });
}
void LogicView::updateInfo() {
    QStringList s;
    if (const int c = rowAt(int(hover.y())); hover.x() > Gutter && c >= 0) {
        with([&](const Source& m) {
            const TraceChannel* t = m.channel(*probes()[size_t(c)].pin);
            const double ps = timeAt(hover.x());
            s << QStringLiteral("%1 @ %2").arg(la ? probes()[size_t(c)].pin->name() : QStringLiteral("CH%1").arg(c)).arg(formatTime(std::max(0.0, ps), psPerPx));
            if (!t) return;
            const auto& e = t->edges;
            const size_t i = size_t(std::upper_bound(e.begin(), e.end(), ps, [](double v, const Edge& x) { return v < double(x.ps); }) - e.begin());
            if (i < 1 || i >= e.size()) return;
            const double w = double(e[i].ps - e[i - 1].ps);
            s << QStringLiteral("脈寬 %1").arg(formatTime(w));
            if (i + 1 < e.size() && e[i - 1].level != Level::Z && e[i - 1].level == e[i + 1].level) {
                const double per = double(e[i + 1].ps - e[i - 1].ps), high = e[i - 1].level == Level::High ? w : per - w;
                s << QStringLiteral("週期 %1 (%2 Hz)").arg(formatTime(per)).arg(1e12 / per, 0, 'g', 6) << QStringLiteral("高電位 %1%").arg(high / per * 100, 0, 'f', 2);
            }
        });
    }
    if (cursor[0] >= 0) s << "A " + formatTime(cursor[0], psPerPx);
    if (cursor[1] >= 0) s << "B " + formatTime(cursor[1], psPerPx);
    if (cursor[0] >= 0 && cursor[1] >= 0) { const double d = std::abs(cursor[1] - cursor[0]); s << QStringLiteral("A–B %1").arg(formatTime(d)) + (d > 0 ? QStringLiteral(" (%1 Hz)").arg(1e12 / d, 0, 'g', 6) : ""); }
    emit info(s.join("    "));
}
void LogicView::wheelEvent(QWheelEvent* e) {
    const double x = std::max<double>(Gutter, e->position().x());
    if (e->modifiers() & Qt::ShiftModifier || e->angleDelta().x()) { left -= (e->angleDelta().x() + e->angleDelta().y()) * psPerPx; setFollow(false); }
    else {
        const double t = timeAt(x);
        psPerPx = std::clamp(psPerPx * std::pow(0.8, e->angleDelta().y() / 120.0), 10.0, 1e12);
        if (!follow) left = t - (x - Gutter) * psPerPx;
    }
    left = std::max(left, -50 * psPerPx);
    updateInfo(); update(); e->accept();
}
void LogicView::mousePressEvent(QMouseEvent* e) { if (e->button() == Qt::LeftButton) { pressAt = e->pos(); pressLeft = left; panning = false; pressMods = e->modifiers(); } }
void LogicView::mouseMoveEvent(QMouseEvent* e) {
    hover = e->position();
    if (e->buttons() & Qt::LeftButton && (panning || std::abs(e->pos().x() - pressAt.x()) > 4)) {
        if (!panning) { panning = true; pressLeft = left; setFollow(false); }
        left = std::max(-50 * psPerPx, pressLeft - (e->pos().x() - pressAt.x()) * psPerPx);
    }
    updateInfo(); update();
}
void LogicView::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || panning || e->pos().x() < Gutter) { panning = false; return; }
    cursor[pressMods & Qt::ShiftModifier ? 1 : 0] = snap(timeAt(e->position().x()), rowAt(e->pos().y()));
    updateInfo(); update();
}
void LogicView::contextMenuEvent(QContextMenuEvent* e) {
    const int c = rowAt(e->pos().y());
    if (c < 0) return;
    auto& pr = probes()[size_t(c)];
    QMenu menu;
    auto add = [&](const QString& t, bool on, auto fn) { QAction* a = menu.addAction(t, [this, fn] { fn(); update(); }); a->setCheckable(true); a->setChecked(on); };
    if (!la) add("UART 解碼:自動(依韌體設定)", pr.decode == Probe::Auto, [&pr] { pr.decode = Probe::Auto; });
    add("UART 解碼:手動指定鮑率…", pr.decode == Probe::Manual, [this, &pr] {
        bool ok; const double b = QInputDialog::getDouble(this, "UART 解碼", "鮑率 (8N1):", pr.format.baud, 1, 1e7, 0, &ok);
        if (ok) { pr.decode = Probe::Manual; pr.format = {b, 8, 'N'}; }
    });
    add("不解碼", pr.decode == Probe::Off || (la && pr.decode == Probe::Auto), [&pr] { pr.decode = Probe::Off; });
    if (la) { menu.exec(e->globalPos()); return; }
    menu.addSeparator();
    menu.addAction(QStringLiteral("拔除 CH%1").arg(c), [this, c] { sim->disconnectProbe(c); });
    menu.exec(e->globalPos());
}
