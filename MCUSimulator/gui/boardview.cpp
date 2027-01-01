#include "boardview.h"
#include "stm32big.h"
#include <QContextMenuEvent>
#include <QMap>
#include <QMenu>
#include <QMouseEvent>
#include <QPainterPath>

BoardView::BoardView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
}
void BoardView::setSimulator(Simulator& s) {
    sim = &s;
    setBoard();
    connect(sim, &Simulator::boardChanged, this, [this] { setBoard(); refresh(); });
    connect(sim, &Simulator::probesChanged, this, [this] { update(); });
}
void BoardView::setBoard() {
    d = &boardDef(sim->board()); live.assign(d->pins.size(), {}); duty.assign(d->leds.size(), 0);
    pressed = hoverBtn = hoverPin = hoverCh = dragCh = dragPin = -1; touching = glassOn = screenOn = false; digits = {}; bars = 0;
}
QTransform BoardView::map() const {
    const QRectF kWorld = d->world;
    const double k = std::min(width() / kWorld.width(), height() / kWorld.height());
    QTransform t;
    t.translate((width() - kWorld.width() * k) / 2, (height() - kWorld.height() * k) / 2);
    t.scale(k, k); t.translate(-kWorld.left(), -kWorld.top());
    return t;
}
QPointF BoardView::chPos(int ch) const { return {d->analyzer.left(), d->analyzer.top() + 8 + ch * 4.6}; }
QPoint BoardView::pinPoint(PinId id) const { for (const auto& p : d->pins) if (p.id == id) return map().map(p.pos).toPoint(); return {}; }
QPoint BoardView::channelPoint(int ch) const { return map().map(chPos(ch)).toPoint(); }
QPoint BoardView::buttonPoint(int i) const { return map().map(d->buttons[size_t(i)].area.boundingRect().center()).toPoint(); }
QPoint BoardView::screenPoint(int x, int y) const { return map().map(d->screen.topLeft() + QPointF((x + .5) * d->screen.width() / 480, (y + .5) * d->screen.height() / 272)).toPoint(); }
int BoardView::pinAt(QPointF q) const {
    for (size_t i = 0; i < d->pins.size(); i++) if (!d->pins[i].label.isEmpty() && QRectF(d->pins[i].pos - QPointF(1.27, 1.27), QSizeF(2.54, 2.54)).contains(q)) return int(i);
    return -1;
}
int BoardView::channelAt(QPointF q) const { for (int c = 0; c < Simulator::Channels; c++) if (QRectF(chPos(c) - QPointF(2.5, 2.2), QSizeF(d->analyzer.width() + 2.5, 4.4)).contains(q)) return c; return -1; }
int BoardView::buttonAt(QPointF q) const { for (size_t i = 0; i < d->buttons.size(); i++) if (d->buttons[i].area.containsPoint(q, Qt::WindingFill)) return int(i); return -1; }

void BoardView::refresh() {
    sim->with([&](Machine& m) {
        for (size_t i = 0; i < d->pins.size(); i++) {
            if (!d->pins[i].id) continue;
            const auto [po, n] = *d->pins[i].id; Gpio& g = *m.gpio[size_t(po)];
            Live& l = live[i];
            const int mode = g.mode(n); l.use = pinUse(m, *d->pins[i].id); l.level = m.pinLevel(po, n);
            static const char* modes[] = {"輸入", "輸出", "複用功能", "類比"};
            l.detail = QString::fromUtf8(modes[mode]);
            if (mode == 2) { if (const PinFunction* f = m.function(po, n)) l.detail += " " + QString::fromStdString(functionName(*f)); else l.detail += QStringLiteral(" AF%1").arg(g.af(n)); }
            if (g.ext[size_t(n)] != Level::Z) l.detail += g.ext[size_t(n)] == Level::High ? ",外部接 1" : ",外部接 0";
        }
        for (size_t i = 0; i < duty.size(); i++) duty[i] = pinDuty(m, d->leds[i].pin.port, d->leds[i].pin.pin);
        if (auto* x = dynamic_cast<Stm32l476*>(&m)) { glassOn = x->lcd->on(); for (int i = 0; i < 6; i++) digits[size_t(i)] = x->lcd->digit(i); bars = x->lcd->bars(); }
        if (auto* x = dynamic_cast<Stm32f746*>(&m)) {
            screenOn = x->displayOn();
            if (screenOn) { std::vector<u32> px; int w, h; x->screen(px, w, h); screen = QImage(reinterpret_cast<const uchar*>(px.data()), w, h, w * 4, QImage::Format_RGB32).copy(); }
        }
    });
    update();
}
QString BoardView::describe(int i) const {
    const auto& p = d->pins[size_t(i)];
    QString s = QStringLiteral("%1-%2  %3").arg(p.connector).arg(p.number).arg(p.label);
    if (!p.id) return s;
    if (p.id->name() != p.label) s += " = " + p.id->name();
    else if (!p.sub.isEmpty()) s += "(" + p.sub + ")";
    static const char* lv[] = {"0", "1", "浮接"};
    return s + QStringLiteral("  %1,電位 %2").arg(live[size_t(i)].detail, QString::fromUtf8(lv[int(live[size_t(i)].level)]));
}
void BoardView::drawWire(QPainter& p, QPointF a, QPointF b, const QColor& c, bool dashed) const {
    QPainterPath w(a);
    const double dx = std::max(6.0, std::abs(a.x() - b.x()) * 0.45);
    w.cubicTo(a - QPointF(dx, 0), b + QPointF(dx * 0.6, b.y() < a.y() ? -2 : 2), b);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 60), 1.0, Qt::SolidLine, Qt::RoundCap)); p.drawPath(w);
    p.setPen(QPen(c, 0.6, dashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap)); p.drawPath(w);
}

void BoardView::paintGlass(Ink& k) const {
    QPainter& p = k.p; const QRectF g = d->glass;
    p.setPen(QPen(QColor("#4c8f7a"), 0.5)); p.setBrush(QColor("#a9b99a")); p.drawRoundedRect(g, .8, .8);
    // 位元 → 線段(格寬 1、高 2);順序與 LcdGlass::digit 相同
    struct S { int bit; double x0, y0, x1, y1; };
    static const S seg[] = {{12, 0, 1, 0, 2}, {13, .5, 1, 1, 1}, {14, 1, 0, 1, 1}, {15, 0, 1, .5, 1}, {8, 0, 2, 1, 2}, {9, 1, 1, 1, 2}, {10, 0, 0, 1, 0}, {11, 0, 0, 0, 1},
        {4, .5, 1, .5, 2}, {6, 1, 0, .5, 1}, {7, 0, 2, .5, 1}, {0, 1, 2, .5, 1}, {2, .5, 0, .5, 1}, {3, 0, 0, .5, 1}};
    const double w = 4, h = 4.3, x0 = g.left() + 2.6, y0 = g.top() + 2.7, dx = 6.1; const QColor lit("#1c241c"), off(60, 80, 60, 26);
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < 6; i++) {
        const u16 v = glassOn ? digits[size_t(i)] : 0; const QPointF o(x0 + i * dx, y0);
        for (const S& s : seg) {
            if (bool(v >> s.bit & 1) != (pass == 1)) continue;
            const QPointF a(s.x0 * w, s.y0 * h), b(s.x1 * w, s.y1 * h), m = (b - a) * (std::abs(s.x1 - s.x0) > 0 && std::abs(s.y1 - s.y0) > 0 ? .17 : .11);
            p.setPen(QPen(pass ? lit : off, .75, Qt::SolidLine, Qt::RoundCap)); p.drawLine(o + a + m, o + b - m);
        }
        p.setPen(Qt::NoPen);
        if (i < 4) for (auto [bit, y] : {std::pair{1, 2.0}, {5, .55}, {5, 1.45}}) if (bool(v >> bit & 1) == (pass == 1)) { p.setBrush(pass ? lit : off); p.drawEllipse(o + QPointF(w + 1, y * h), .45, .45); }
    }
    for (int i = 0; i < 4; i++) { p.setBrush(glassOn && (bars >> i & 1) ? lit : off); p.setPen(Qt::NoPen); p.drawRect(QRectF(g.right() - 3.1, g.bottom() - 3.4 - i * 2.4, 2, 1.4)); }
}
// ---------------------------------------------------------------- 排針、腳位與顏色說明
namespace {
const QString OnBoard = QStringLiteral("板上訊號");      // 沒有排針、只畫成圓點的訊號
constexpr double PinRadius = .9;

/// 腳位用途的文字顏色:比圓點深,在淺色底上才看得清楚
QColor useTextColor(PinKind kind) { return kindColor(kind).darker(145); }
}

bool BoardView::isStrong(size_t i) const {
    const BoardPin& pin = d->pins[i];
    return pin.id && (int(i) == hoverPin || sim->channelOf(*pin.id) >= 0);
}

/// Nucleo 的同一腳位常同時接到 Arduino 與 morpho 排針;只在 Arduino 那一側標註,避免擠在一起
bool BoardView::useShownElsewhere(const BoardPin& pin) const {
    auto isMorpho = [](const QString& connector) { return connector == "CN7" || connector == "CN10"; };
    if (d->id != "nucleo-f030" || !isMorpho(pin.connector)) return false;
    for (const BoardPin& other : d->pins)
        if (other.id == pin.id && !isMorpho(other.connector)) return true;
    return false;
}

void BoardView::paintConnectors(Ink& k) const {
    QMap<QString, QRectF> areas;
    for (const BoardPin& pin : d->pins) {
        const QRectF spot(pin.pos, QSizeF(.001, .001));
        QRectF& area = areas[pin.connector];
        area = area.isNull() ? spot : area.united(spot);
    }
    for (auto it = areas.cbegin(); it != areas.cend(); ++it) {
        if (it.key() == OnBoard) continue;
        const QRectF area = it.value();
        k.p.setPen(Qt::NoPen); k.p.setBrush(Ink::body);
        k.p.drawRect(area.adjusted(-1.27, -1.27, 1.27, 1.27));
        const bool vertical = area.height() >= area.width();
        if (vertical) k.text({area.center().x() - 5, area.top() - 3.9, 10, 2.5}, Qt::AlignCenter, it.key(), 1.7, Ink::silk);
    }
}

void BoardView::paintPinTexts(Ink& k) const {
    for (size_t i = 0; i < d->pins.size(); i++) {
        if (d->pins[i].side == Qt::AlignTop) paintRowPinText(k, i);
        else paintSidePinText(k, i);
    }
}

/// 圓點:填色 = 電位與用途,外框 = 接上的探針
void BoardView::paintPinDot(QPainter& p, size_t i) const {
    const BoardPin& pin = d->pins[i];
    const bool onBoard = pin.connector == OnBoard;
    const int channel = pin.id ? sim->channelOf(*pin.id) : -1;

    QPen border = onBoard ? QPen(Ink::silk, .2) : QPen(Qt::NoPen);
    if (channel >= 0) border = QPen(Simulator::color(channel), .55);
    else if (isStrong(i)) border = QPen(onBoard ? Ink::dark : QColor(Qt::white), .35);

    const QColor power("#4a545a");
    p.setPen(border); p.setBrush(pin.id ? pinColor(live[i].use, live[i].level) : power);
    p.drawEllipse(pin.pos, PinRadius, PinRadius);
}

void BoardView::paintRowPinText(Ink& k, size_t i) const {
    const BoardPin& pin = d->pins[i];
    const QColor color = pin.id ? Ink::dark : Ink::silk;
    auto line = [&](double dy, const QString& s, double size, const QColor& c, bool bold) {
        k.text({pin.pos.x() - 5, pin.pos.y() + dy, 10, 2.4}, Qt::AlignCenter, s, size, c, bold);
    };
    line(-3.9, pin.label, 1.6, color, isStrong(i));
    line(1.3, pin.sub, 1.6, color, isStrong(i));
    if (!pin.id) return;

    // 排針間距小,「I2C3 SDA」拆成兩行;板上訊號間距大,寫成一行
    const PinUse& use = live[i].use;
    const QStringList lines = pin.connector == OnBoard ? QStringList{use.text} : use.text.split(' ');
    for (int n = 0; n < lines.size(); n++) line(3.2 + n * 1.7, lines[n], 1.4, useTextColor(use.kind), true);
}

void BoardView::paintSidePinText(Ink& k, size_t i) const {
    const BoardPin& pin = d->pins[i];
    const bool left = pin.side == Qt::AlignLeft, onBoard = pin.connector == OnBoard;
    const bool outside = (pin.connector == "CN7" && left) || (pin.connector == "CN10" && !left);     // 標籤在板子外面
    const double gap = outside ? 2.9 : 1.7, size = 1.75;
    const QString label = onBoard ? pin.label + " " + pin.sub : pin.label;
    const Qt::Alignment align = (left ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter;
    auto text = [&](double distance, double dy, const QString& s, double h, const QColor& c, bool bold) {
        const double x = left ? pin.pos.x() - distance - 20 : pin.pos.x() + distance;
        k.text({x, pin.pos.y() - 1.25 + dy, 20, 2.5}, align, s, h, c, bold);
    };

    text(gap, onBoard ? -.7 : 0, label, size, !pin.id ? Ink::silk : outside ? k.outside : Ink::dark, isStrong(i));
    if (!pin.id || useShownElsewhere(pin)) return;

    const PinUse& use = live[i].use;
    const bool darkTheme = k.outside.lightness() > 128;
    const QColor color = outside && darkTheme ? kindColor(use.kind) : useTextColor(use.kind);
    if (onBoard) text(gap, 1.15, use.text, 1.4, color, true);
    else text(gap + k.textWidth(label, size, isStrong(i)) + .8, 0, use.text, 1.4, color, true);
}

void BoardView::paintLegend(Ink& k) const {
    const QRectF area = d->legend;
    k.p.setPen(QPen(Ink::silk, .25)); k.p.setBrush(QColor("#f6f8f9"));
    k.p.drawRoundedRect(area, 1.2, 1.2);

    double y = area.top() + 2;
    auto title = [&](const QString& s) {
        k.text({area.left() + 1.4, y - 1.3, area.width() - 2, 2.6}, Qt::AlignLeft | Qt::AlignVCenter, s, 1.75, Ink::dark, true);
        y += 2.9;
    };
    auto row = [&](const QColor& color, const QString& name) {
        k.p.setPen(QPen(Ink::silk, .2)); k.p.setBrush(color);
        k.p.drawEllipse(QPointF(area.left() + 2.6, y), PinRadius, PinRadius);
        k.text({area.left() + 4.6, y - 1.3, area.width() - 5, 2.6}, Qt::AlignLeft | Qt::AlignVCenter, name, 1.7, Ink::dark);
        y += 2.8;
    };
    title("有電 (1):依用途");
    for (const PinKindStyle& style : pinKindStyles()) row(style.color, style.name);
    y += .6;
    title("其他狀態");
    row(PinStateColor::Low, "沒電 (0)");
    row(PinStateColor::Floating, "浮接");
    row(PinStateColor::Analog, "類比");
}

void BoardView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing); p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setTransform(map());
    Ink k{p, font(), palette().color(QPalette::WindowText)};
    const QColor ink = Ink::dark, silk = Ink::silk;
    auto text = [&](QRectF r, int al, const QString& s, double h, const QColor& c, bool bold = false) { k.text(r, al, s, h, c, bold); };
    d->paint(k);
    if (!d->glass.isNull()) paintGlass(k);
    if (!d->screen.isNull()) {
        p.fillRect(d->screen, Qt::black);
        if (screenOn && !screen.isNull()) p.drawImage(d->screen, screen); else text(d->screen, Qt::AlignCenter, sim->loaded() ? "螢幕未啟用" : "", 2.6, QColor("#59656c"));
    }
    // 按鍵與 LED
    auto round = [&](QRectF r, const QColor& c, bool down) {
        p.setPen(QPen(silk, 0.25)); p.setBrush(QColor("#d5dade")); p.drawRoundedRect(r, .5, .5);
        p.setBrush(down ? c.darker(140) : c); const double q = r.width() * (down ? .32 : .37); p.drawEllipse(r.center(), q, q);
    };
    for (size_t i = 0; i < d->buttons.size(); i++) {
        const auto& b = d->buttons[i]; const bool down = int(i) == pressed;
        if (b.round) { round(b.area.boundingRect(), b.color, down); text(b.labelAt, Qt::AlignCenter, b.label, 1.9, ink); }
        else { p.setPen(QPen(QColor("#1d6f99"), 0.25)); p.setBrush(down ? b.color.darker(160) : int(i) == hoverBtn ? b.color.lighter(120) : b.color); p.drawPolygon(b.area); }
    }
    round(d->reset, QColor("#333333"), false);
    text(d->screen.isNull() ? QRectF(d->reset.left() - 4, d->reset.top() - 3, d->reset.width() + 8, 2.6) : QRectF(d->reset.left() - 9, d->reset.top() + 1.2, 8.5, 2.6), Qt::AlignCenter, "重置", 1.9, ink);
    for (size_t i = 0; i < d->leds.size(); i++) {
        const auto& l = d->leds[i]; const double v = duty[i] > 0 ? .25 + .75 * duty[i] : 0; const QColor base("#cfd8d2");      // 亮度隨 PWM 佔空比
        const QColor c(int(base.red() + (l.color.red() - base.red()) * v), int(base.green() + (l.color.green() - base.green()) * v), int(base.blue() + (l.color.blue() - base.blue()) * v));
        p.setPen(QPen(silk, 0.2)); p.setBrush(c); p.drawRect(QRectF(l.pos - QPointF(1, .6), QSizeF(2, 1.2)));
        if (v > 0) { QColor a = l.color, z = l.color; a.setAlpha(int(160 * v)); z.setAlpha(0); QRadialGradient g(l.pos, 4); g.setColorAt(0, a); g.setColorAt(1, z); p.setPen(Qt::NoPen); p.setBrush(g); p.drawEllipse(l.pos, 4, 4); }
        const bool right = d->screen.isNull() && i + 1 <= d->leds.size() && d->leds.size() > 1;
        text(right ? QRectF(l.pos.x() - 15.5, l.pos.y() - 1.3, 13, 2.6) : d->screen.isNull() ? QRectF(l.pos.x() - 15, l.pos.y() - 1.3, 13, 2.6) : QRectF(l.pos.x() + 2, l.pos.y() - 1.3, 13, 2.6), (d->screen.isNull() ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, l.label, 1.9, ink);
    }

    paintConnectors(k);
    for (size_t i = 0; i < d->pins.size(); i++) paintPinDot(p, i);
    paintLegend(k);

    // 邏輯分析儀
    const QRectF kLa = d->analyzer;
    p.setPen(QPen(QColor("#0b1215"), 0.3)); p.setBrush(QColor("#2b343a")); p.drawRoundedRect(kLa, 1.6, 1.6);
    text({kLa.left(), kLa.top() + 1.2, kLa.width(), 3}, Qt::AlignCenter, "邏輯分析儀", 2.2, QColor("#e6ecef"), true);
    for (int c = 0; c < Simulator::Channels; c++) {
        const QPointF q = chPos(c); const auto& pr = sim->probes[size_t(c)];
        if (c == hoverCh || c == dragCh) { p.setPen(Qt::NoPen); p.setBrush(QColor(255, 255, 255, 28)); p.drawRect(QRectF(q.x(), q.y() - 2.1, kLa.width(), 4.2)); }
        p.setPen(QPen(Simulator::color(c), 0.5)); p.setBrush(pr.pin ? Simulator::color(c) : QColor("#2b343a")); p.drawEllipse(q, 1.1, 1.1);
        text({q.x() + 2.4, q.y() - 1.5, 16, 3}, Qt::AlignLeft | Qt::AlignVCenter, pr.pin ? QStringLiteral("CH%1  %2").arg(c).arg(pr.pin->name()) : QStringLiteral("CH%1  –").arg(c), 2.1, pr.pin ? QColor("#ffffff") : QColor("#93a1a9"), pr.pin.has_value());
    }
    for (int c = 0; c < Simulator::Channels; c++) {
        if (!sim->probes[size_t(c)].pin) continue;
        // 同一腳位可能出現在兩個排針:接到離分析儀較近的那一個
        const BoardPin* best = nullptr;
        for (const auto& b : d->pins) if (b.id == sim->probes[size_t(c)].pin && (!best || b.pos.x() > best->pos.x())) best = &b;
        if (best) drawWire(p, chPos(c), best->pos, Simulator::color(c), false);
    }
    if (dragCh >= 0) drawWire(p, chPos(dragCh), hoverPin >= 0 ? d->pins[size_t(hoverPin)].pos : dragPos, Simulator::color(dragCh), true);
    paintPinTexts(k);                                              // 最後才寫字,不會被接線蓋住
}

void BoardView::setButton(int i) {
    if (pressed == i) return;
    sim->with([&](Machine& m) {
        if (pressed >= 0) { const auto& b = d->buttons[size_t(pressed)]; m.setPin(b.pin.port, b.pin.pin, b.idle); }
        if (i >= 0) { const auto& b = d->buttons[size_t(i)]; m.setPin(b.pin.port, b.pin.pin, b.active); }
    });
    pressed = i;
    update();
}
void BoardView::touch(QPointF q, bool down) {
    touching = down;
    const int x = std::clamp(int((q.x() - d->screen.left()) * 480 / d->screen.width()), 0, 479), y = std::clamp(int((q.y() - d->screen.top()) * 272 / d->screen.height()), 0, 271);
    sim->with([&](Machine& m) { if (auto* f = dynamic_cast<Stm32f746*>(&m)) f->touch(down ? std::vector<Ft5336::Point>{{x, y}} : std::vector<Ft5336::Point>{}); });
}
void BoardView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const QPointF q = map().inverted().map(e->position());
    if (const int b = buttonAt(q); b >= 0) { setButton(b); return; }
    if (d->reset.contains(q)) { emit resetClicked(); return; }
    if (d->screen.contains(q)) { touch(q, true); return; }
    dragPos = q; dragCh = channelAt(q);
    if (dragCh < 0) {                                              // 從腳位開始:點一下接到空通道,拖曳則同樣使用該通道
        dragPin = pinAt(q);
        if (dragPin >= 0 && !d->pins[size_t(dragPin)].id) dragPin = -1;
    }
    update();
}
void BoardView::mouseMoveEvent(QMouseEvent* e) {
    const QPointF q = map().inverted().map(e->position());
    if (touching) { touch(q, true); return; }
    dragPos = q; hoverBtn = buttonAt(q);
    hoverPin = pinAt(q); hoverCh = dragCh >= 0 ? -1 : channelAt(q);
    setCursor((hoverPin >= 0 && d->pins[size_t(hoverPin)].id) || hoverCh >= 0 || hoverBtn >= 0 || d->reset.contains(q) || d->screen.contains(q) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (hoverPin >= 0) emit hint(describe(hoverPin) + (d->pins[size_t(hoverPin)].id ? "  (點一下接上探針,右鍵更多選項)" : ""));
    else if (hoverBtn >= 0) emit hint(d->buttons[size_t(hoverBtn)].label);
    else if (d->screen.contains(q)) emit hint("觸控螢幕:按住左鍵即為觸摸");
    else if (hoverCh >= 0) emit hint("從通道拖曳到腳位即可接線,右鍵可拔除");
    else emit hint({});
    update();
}
void BoardView::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    setButton(-1);
    const QPointF q = map().inverted().map(e->position());
    if (touching) { touch(q, false); return; }
    const int target = pinAt(q);
    if (dragCh >= 0) { if (target >= 0 && d->pins[size_t(target)].id) sim->connectProbe(dragCh, *d->pins[size_t(target)].id); }
    else if (dragPin >= 0) {
        const PinId id = *d->pins[size_t(dragPin)].id; const int onCh = channelAt(q);
        if (onCh >= 0) sim->connectProbe(onCh, id);
        else if (target == dragPin && sim->channelOf(id) < 0) { const int c = sim->freeChannel(); if (c >= 0) sim->connectProbe(c, id); else emit hint("8 個通道都已使用,請先拔除一個"); }
    }
    dragCh = dragPin = -1;
    update();
}
void BoardView::leaveEvent(QEvent*) { hoverPin = hoverCh = hoverBtn = -1; emit hint({}); update(); }
void BoardView::contextMenuEvent(QContextMenuEvent* e) {
    const QPointF q = map().inverted().map(QPointF(e->pos()));
    QMenu menu;
    if (const int i = pinAt(q); i >= 0 && d->pins[size_t(i)].id) {
        const PinId id = *d->pins[size_t(i)].id;
        QMenu* to = menu.addMenu("接到通道");
        for (int c = 0; c < Simulator::Channels; c++) {
            const auto& pr = sim->probes[size_t(c)];
            to->addAction(pr.pin ? QStringLiteral("CH%1(取代 %2)").arg(c).arg(pr.pin->name()) : QStringLiteral("CH%1").arg(c), [this, c, id] { sim->connectProbe(c, id); });
        }
        if (const int c = sim->channelOf(id); c >= 0) menu.addAction(QStringLiteral("拔除 CH%1").arg(c), [this, c] { sim->disconnectProbe(c); });
        menu.addSeparator();
        const Level now = sim->with([&](Machine& m) { return m.gpio[size_t(id.port)]->ext[size_t(id.pin)]; });
        const std::pair<const char*, Level> opts[] = {{"外部輸入:浮接", Level::Z}, {"外部輸入:1 (VDD)", Level::High}, {"外部輸入:0 (GND)", Level::Low}};
        for (auto [t, l] : opts) { QAction* a = menu.addAction(QString::fromUtf8(t), [this, id, l = l] { sim->with([&](Machine& m) { m.setPin(id.port, id.pin, l); }); }); a->setCheckable(true); a->setChecked(now == l); }
    } else if (const int c = channelAt(q); c >= 0 && sim->probes[size_t(c)].pin) {
        menu.addAction(QStringLiteral("拔除 CH%1").arg(c), [this, c] { sim->disconnectProbe(c); });
    } else return;
    menu.exec(e->globalPos());
}
