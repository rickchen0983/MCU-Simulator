#include "lawindow.h"
#include <QtWidgets>
#include <stdexcept>

LaWindow::LaWindow(QWidget* parent) : QWidget(parent) {
    setWindowTitle("實體 LA — 邏輯分析儀");
    logic = new LogicView(la); wave = new WavePanel(logic);
    auto* bar = new QHBoxLayout; bar->setContentsMargins(6, 6, 6, 2);
    run = new QPushButton("開始擷取"); run->setShortcut(Qt::Key_F5); run->setToolTip("F5"); bar->addWidget(run);
    bar->addWidget(new QLabel("取樣率")); rate = new QComboBox; bar->addWidget(rate);
    for (int r : {1, 2, 4, 8, 12, 24}) rate->addItem(QStringLiteral("%1 MHz").arg(r), r * 1000000);
    rate->setCurrentIndex(2); rate->setToolTip("至少選訊號頻率的 4 倍,建議 10 倍");
    bar->addSpacing(8); bar->addWidget(new QLabel("顯示通道"));
    for (int i = 0; i < 8; i++) {
        auto* b = show8[i] = new QPushButton(QStringLiteral("CH%1").arg(i + 1)); b->setCheckable(true); b->setChecked(true); b->setMaximumWidth(48); b->setToolTip("顯示或隱藏這個通道(編號同機殼標示)"); bar->addWidget(b);
        connect(b, &QPushButton::toggled, this, [this, i](bool on) { auto& p = logic->laProbes[size_t(i)]; if (on) p.pin = PinId{-1, i}; else p = {}; logic->channelsChanged(); wave->channelsChanged(); });
    }
    bar->addStretch(1);
    auto* file = new QPushButton("開啟…"); file->setToolTip("重新開啟之前儲存的 LA 記錄"); bar->addWidget(file); auto* save = new QPushButton("儲存…"); save->setToolTip("儲存全部通道,之後可以重新開啟、解析"); bar->addWidget(save);
    connect(file, &QPushButton::clicked, this, [this] { const QString f = QFileDialog::getOpenFileName(this, "開啟 LA 記錄", {}, "LA 記錄 (*.mcula)"); if (!f.isEmpty()) openFile(f); });
    connect(save, &QPushButton::clicked, this, [this] { const QString f = QFileDialog::getSaveFileName(this, "儲存 LA 記錄", QDateTime::currentDateTime().toString("'LA_'yyyyMMdd_HHmmss'.mcula'"), "LA 記錄 (*.mcula)"); if (!f.isEmpty()) saveFile(f); });
    auto* tb = new QHBoxLayout; tb->setContentsMargins(6, 0, 6, 0); tb->addWidget(new QLabel("觸發"));
    trigCh = new QComboBox; trigCh->addItem("不使用", -1); for (int i = 0; i < 8; i++) trigCh->addItem(QStringLiteral("CH%1").arg(i + 1), i); tb->addWidget(trigCh); trigCh->setToolTip("等到這個通道出現指定的邊緣才保留記錄;下次開始擷取時生效");
    trigEdge = new QComboBox; trigEdge->addItems({"上升緣", "下降緣", "任一邊緣"}); trigEdge->setCurrentIndex(1); tb->addWidget(trigEdge);
    auto times = [&](const char* name, std::initializer_list<std::pair<const char*, double>> v, int at) { auto* c = new QComboBox; for (auto [n, s] : v) c->addItem(n, s); c->setCurrentIndex(at); tb->addWidget(new QLabel(name)); tb->addWidget(c); return c; };
    trigBefore = times("保留觸發前", {{"0", 0}, {"1 ms", 1e-3}, {"10 ms", 1e-2}, {"100 ms", .1}, {"1 s", 1}}, 2);
    trigAfter = times("觸發後記錄", {{"直到停止", 0}, {"1 ms", 1e-3}, {"10 ms", 1e-2}, {"100 ms", .1}, {"1 s", 1}, {"10 s", 10}}, 3);
    auto trigUi = [this] { const bool on = trigCh->currentData().toInt() >= 0; for (auto* c : {trigEdge, trigBefore, trigAfter}) c->setEnabled(on); }; connect(trigCh, &QComboBox::activated, this, trigUi); trigUi();
    state = new QLabel; tb->addSpacing(12); tb->addWidget(state, 1);
    notice = new QLabel; notice->setWordWrap(true); notice->setMargin(7); notice->setTextFormat(Qt::PlainText); notice->hide();
    auto* split = new QSplitter(Qt::Horizontal); split->addWidget(wave); split->addWidget(tabs = new QTabWidget); split->setStretchFactor(0, 1); split->setSizes({860, 440});
    auto* mb = new QWidget; auto* mv = new QVBoxLayout(mb); mv->setContentsMargins(0, 0, 0, 0); range = new QLabel; range->setWordWrap(true); range->setMargin(4); mv->addWidget(range);
    table = new QTableWidget(0, 6); table->setHorizontalHeaderLabels({"頻率", "週期", "Duty", "高電位寬度", "低電位寬度", "邊緣數"}); table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents); mv->addWidget(table, 1);
    tabs->addTab(mb, "量測"); tabs->addTab(wave->framesBox, "協定解析");
    device = new QLabel; ports = new QLabel; device->setTextFormat(Qt::PlainText); ports->setTextFormat(Qt::PlainText); auto* foot = new QHBoxLayout; foot->setContentsMargins(8, 2, 8, 4); foot->addWidget(device); foot->addSpacing(24); foot->addWidget(ports, 1);
    auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(2); v->addWidget(notice); v->addLayout(bar); v->addLayout(tb); v->addWidget(split, 1); v->addLayout(foot);
    connect(wave, &WavePanel::decoding, this, [this](bool on) { tabs->setCurrentIndex(on); });
    connect(wave, &WavePanel::notice, this, &LaWindow::setNotice); connect(wave, &WavePanel::message, this, [this](const QString& s) { setNotice(s, false); });
    connect(run, &QPushButton::clicked, this, [this] { if (la.capturing()) la.stop(); else { wave->restart(); setNotice({}, false); setWindowTitle("實體 LA — 邏輯分析儀"); firedPs = -1;
        la.start(rate->currentData().toInt(), {trigCh->currentData().toInt(), RealLa::Trigger::Edge(trigEdge->currentIndex()), trigBefore->currentData().toDouble(), trigAfter->currentData().toDouble()}); } refresh(); });
    connect(&la, &RealLa::finished, this, [this](const QString& e) { if (!e.isEmpty()) setNotice(e, true); refresh(); refreshDevice(); if (firedPs >= 0) logic->fit(); wave->tick(); refreshMeasure(); logic->update(); });
    auto* fast = new QTimer(this); connect(fast, &QTimer::timeout, this, [this] { if (isVisible() && la.capturing()) logic->update(); }); fast->start(33);
    auto* slow = new QTimer(this); connect(slow, &QTimer::timeout, this, [this] { if (isVisible()) { refresh(); wave->tick(); if (++ticks % 3 == 0 && tabs->currentIndex() == 0) refreshMeasure(); if (ticks % 10 == 0) refreshDevice(); } });
    refreshDevice(); refresh(); refreshMeasure(); slow->start(200);
    resize(1320, 620);
}
void LaWindow::setNotice(const QString& s, bool error) {
    notice->setText(s); notice->setVisible(!s.isEmpty());
    notice->setStyleSheet(error ? "background:#b3261e;color:white;font-weight:600" : "background:#2e5f3a;color:white");
}
void LaWindow::refresh() {
    const bool on = la.capturing(); run->setText(on ? "停止擷取" : "開始擷取"); run->setShortcut(Qt::Key_F5); rate->setEnabled(!on);      // 換文字會清掉快速鍵
    bool armed; double fired; { auto l = la.lock(); armed = la.armed; fired = la.triggerPs; }
    if (fired >= 0 && firedPs < 0 && on) firedPs = fired;
    const double t = logic->now(); const QString len = LogicView::formatTime(t, 1e10), mark = fired >= 0 ? ",觸發於 " + LogicView::formatTime(fired) : QString();
    state->setText(on ? t <= 0 ? "正在連接 LA…" : armed ? "等待觸發…" : "擷取中 " + len + mark : armed && t > 0 ? "已停止,沒有發生觸發" : t > 0 ? "已停止,共 " + len + mark : "尚未擷取");
}
void LaWindow::closeEvent(QCloseEvent* e) { la.stop(); QWidget::closeEvent(e); }
void LaWindow::refreshDevice() {
    const auto s = RealLa::status();
    device->setText("LA:" + (!s.found ? QString("未連線,請檢查 USB 線與 POW 燈") : (s.where.isEmpty() ? QString("已連線") : "已連線於 " + s.where) + (!s.driver ? ",沒有 WinUSB 驅動" : s.firmware ? ",驅動正常,韌體已載入" : ",驅動正常,開始擷取時載入韌體")));
    device->setStyleSheet(s.found && s.driver ? "color:#2b8a3e;font-weight:600" : "color:#c92a2a;font-weight:600");
    const QStringList p = RealLa::comPorts(); ports->setText("COM port:" + (p.isEmpty() ? QString("沒有") : p.join("、")) + " (LA 不使用 COM port)");
}
/// 有 A、B 兩個游標時量測兩者之間,否則為最近的記錄
void LaWindow::refreshMeasure() {
    const double a = logic->cursorPs(0), b = logic->cursorPs(1); const bool part = a >= 0 && b >= 0 && a != b; constexpr size_t Most = 200000;
    struct Row { QString name; Measure m; }; std::vector<Row> rows; bool cut = false;
    logic->with([&](const LogicView::Source& s) {
        for (const auto& p : logic->probes()) if (p.pin) {
            const TraceChannel& c = *s.channel(*p.pin); u64 from = part ? u64(std::min(a, b)) : 0; const u64 to = part ? u64(std::max(a, b)) : logic->frozen() ? u64(logic->frozenPs) : ~0ull;
            if (!part && c.edges.size() > Most) { from = c.edges[c.edges.size() - Most].ps; cut = true; }
            rows.push_back({p.pin->name(), measure(c, from, to)});
        }
    });
    range->setText(part ? "量測範圍:游標 A 到 B" : cut ? "量測範圍:每個通道最近的 20 萬個邊緣" : "量測範圍:全部記錄。在波形上點一下放 A、Shift+點一下放 B,可只量其中一段");
    table->setRowCount(int(rows.size())); QStringList names;
    auto tm = [](double s) { return LogicView::formatTime(s * 1e12); }; auto span = [&](double lo, double hi) { return hi <= 0 ? QString("—") : tm(lo) == tm(hi) ? tm(lo) : tm(lo) + " ~ " + tm(hi); };
    for (int r = 0; r < int(rows.size()); r++) {
        const Measure& m = rows[size_t(r)].m; names << rows[size_t(r)].name; const bool on = m.cycles > 0;
        const double f = m.freq; const QString hz = f >= 1e6 ? QString::number(f / 1e6, 'f', 4) + " MHz" : f >= 1e3 ? QString::number(f / 1e3, 'f', 4) + " kHz" : QString::number(f, 'f', 3) + " Hz";
        const QStringList v{on ? hz : "—", on ? span(m.minPeriod, m.maxPeriod) : "—", on ? QString::number(m.duty * 100, 'f', 2) + " %" : "—", span(m.minHigh, m.maxHigh), span(m.minLow, m.maxLow), QString::number(m.edges)};
        for (int c = 0; c < 6; c++) { auto* i = table->item(r, c); if (!i) table->setItem(r, c, i = new QTableWidgetItem); if (i->text() != v[c]) i->setText(v[c]); }
    }
    table->setVerticalHeaderLabels(names);
}
bool LaWindow::saveFile(const QString& f) { try { la.save(f); setNotice("已儲存 " + f, false); return true; } catch (const std::exception& e) { setNotice("無法儲存:" + QString::fromUtf8(e.what()), true); return false; } }
bool LaWindow::openFile(const QString& f) {
    la.stop();
    try { la.open(f); } catch (const std::exception& e) { setNotice("無法開啟 " + QFileInfo(f).fileName() + ":" + QString::fromUtf8(e.what()), true); return false; }
    wave->restart(); setNotice({}, false); setWindowTitle(QFileInfo(f).fileName() + " — 實體 LA"); wave->channelsChanged(); logic->fit(); refresh(); wave->tick(); refreshMeasure(); return true;
}
