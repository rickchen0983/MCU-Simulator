#include "wavepanel.h"
#include <QtWidgets>
#include <fstream>

WavePanel::WavePanel(LogicView* view, QWidget* parent) : QWidget(parent), logic(view) {
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    frames = new QTreeWidget; frames->setColumnCount(2); frames->setHeaderLabels({"時間", "內容"}); frames->setRootIsDecorated(false); frames->setUniformRowHeights(true); frames->setFont(mono);
    frames->setSelectionMode(QAbstractItemView::ExtendedSelection); frames->setToolTip("點一下跳到波形上的位置;Ctrl+C 複製選取的列"); frames->setTextElideMode(Qt::ElideNone); frames->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    connect(frames, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* i) {
        const double a = i->data(0, Qt::UserRole).toDouble(), b = i->data(0, Qt::UserRole + 1).toDouble(), pad = std::max((b - a) * 0.08, 1e6);
        logic->zoomTo(std::max(0.0, a - pad), b + pad);
    });
    auto* copy = new QShortcut(QKeySequence::Copy, frames, nullptr, nullptr, Qt::WidgetShortcut);
    connect(copy, &QShortcut::activated, this, [this] { QStringList l; for (int i = 0; i < frames->topLevelItemCount(); i++) if (auto* it = frames->topLevelItem(i); it->isSelected()) l << it->text(0) + '\t' + it->text(1); QApplication::clipboard()->setText(l.join('\n')); });
    framesBox = new QWidget; auto* fv = new QVBoxLayout(framesBox); fv->setContentsMargins(0, 0, 0, 0); fv->setSpacing(2); auto* fb = new QHBoxLayout; fv->addLayout(fb); fv->addWidget(frames, 1);
    search = new QLineEdit; search->setPlaceholderText("搜尋,例如 0x38 或 5A"); search->setClearButtonEnabled(true); fb->addWidget(search, 1); found = new QLabel;
    auto* prev = new QPushButton("上一筆"); auto* next = new QPushButton("下一筆"); fb->addWidget(prev); fb->addWidget(next); fb->addWidget(found);
    connect(prev, &QPushButton::clicked, this, [this] { find(-1); }); connect(next, &QPushButton::clicked, this, [this] { find(1); }); connect(search, &QLineEdit::returnPressed, this, [this] { find(1); });
    connect(search, &QLineEdit::textChanged, this, [this] { at = -1; found->clear(); });
    // ---- 波形區 ----
    auto* bl = new QVBoxLayout(this); bl->setContentsMargins(0, 0, 0, 0); bl->setSpacing(2);
    auto* bar = new QHBoxLayout; bar->setContentsMargins(6, 4, 6, 0);
    auto* title = new QLabel("<b>波形</b>"); bar->addWidget(title);
    auto btn = [&](const QString& t, auto fn) { auto* b = new QPushButton(t); connect(b, &QPushButton::clicked, this, fn); bar->addWidget(b); return b; };
    auto* fol = btn("跟隨最新", [] {}); fol->setCheckable(true); fol->setChecked(true);
    connect(fol, &QPushButton::toggled, this, [this](bool on) { if (on) hold->setChecked(false); logic->follow = on; logic->update(); });
    connect(logic, &LogicView::followChanged, fol, &QPushButton::setChecked);
    hold = btn("暫停顯示", [] {}); hold->setCheckable(true); hold->setToolTip(logic->real() ? "凍結波形與協定解析清單,擷取不中斷;再按一次回到最新" : "凍結波形與協定解析清單,韌體繼續執行、記錄也不中斷;再按一次回到最新");
    connect(hold, &QPushButton::toggled, this, [this](bool on) { hold->setText(on ? "繼續顯示" : "暫停顯示"); logic->freeze(on); refreshFrames(); });
    btn("顯示全部", [this] { logic->fit(); });
    btn("清除記錄", [this] { hold->setChecked(false); logic->clearRecord(); logic->clearCursors(); });
    btn("匯出…", [this] { exportTrace(); });
    proto = new QComboBox; proto->addItem("關閉", BusConfig::None); for (auto p : {BusConfig::I2c, BusConfig::Spi, BusConfig::Can, BusConfig::I2s, BusConfig::OneWire}) proto->addItem(LogicView::protoName(p), p);
    proto->setToolTip(logic->real() ? "把波形解析成資料;UART 請在通道上按右鍵設定" : "把波形解析成資料(UART 會自動解析)");
    bar->addSpacing(8); bar->addWidget(new QLabel("協定解析")); bar->addWidget(proto); connect(proto, &QComboBox::activated, this, [this] { chooseProtocol(); });
    info = new QLabel; info->setFont(mono); info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); bar->addWidget(info, 1);
    connect(logic, &LogicView::info, info, &QLabel::setText);
    logic->setToolTip("滾輪縮放,拖曳平移\n點一下放游標 A,Shift+點一下放游標 B(自動吸附邊緣)\n右鍵設定 UART 解碼");
    busBar = new QWidget; auto* bb = new QHBoxLayout(busBar); bb->setContentsMargins(6, 0, 6, 0);
    for (int i = 0; i < 4; i++) {
        busLabel[i] = new QLabel; busCh[i] = new QComboBox; busCh[i]->setSizeAdjustPolicy(QComboBox::AdjustToContents); bb->addWidget(busLabel[i]); bb->addWidget(busCh[i]);
        connect(busCh[i], &QComboBox::activated, this, [this] { applyBus(); });
    }
    spiOnly = new QWidget; auto* so = new QHBoxLayout(spiOnly); so->setContentsMargins(0, 0, 0, 0);
    spiMode = new QComboBox; for (int i = 0; i < 4; i++) spiMode->addItem(QStringLiteral("模式 %1 (CPOL=%2 CPHA=%3)").arg(i).arg(i >> 1).arg(i & 1));
    spiBits = new QSpinBox; spiBits->setRange(4, 16); spiBits->setValue(8); spiBits->setSuffix(" 位元");
    spiOrder = new QComboBox; spiOrder->addItems({"MSB 先", "LSB 先"});
    for (QWidget* x : std::initializer_list<QWidget*>{spiMode, spiBits, spiOrder}) so->addWidget(x);
    connect(spiMode, &QComboBox::activated, this, [this] { applyBus(); }); connect(spiOrder, &QComboBox::activated, this, [this] { applyBus(); }); connect(spiBits, &QSpinBox::valueChanged, this, [this] { applyBus(); });
    bb->addWidget(spiOnly);
    i2sOnly = new QWidget; auto* io = new QHBoxLayout(i2sOnly); io->setContentsMargins(0, 0, 0, 0); i2sMode = new QComboBox; i2sMode->addItems({"標準 (Philips)", "靠左對齊"}); i2sBits = new QComboBox; for (int b : {16, 24, 32}) i2sBits->addItem(QStringLiteral("%1 位元").arg(b), b); io->addWidget(i2sMode); io->addWidget(i2sBits); bb->addWidget(i2sOnly);
    canOnly = new QWidget; auto* co = new QHBoxLayout(canOnly); co->setContentsMargins(0, 0, 0, 0); canRate = new QComboBox; for (double r : {10e3, 20e3, 33333., 50e3, 83333., 100e3, 125e3, 250e3, 500e3, 800e3, 1e6}) canRate->addItem(QStringLiteral("%1 kbit/s").arg(r / 1000), r); canRate->setCurrentIndex(8); co->addWidget(canRate); bb->addWidget(canOnly);
    canRate->setToolTip("量測點須為 CAN 收發器的 RXD / TXD(3.3 V 邏輯),不可直接接 CANH / CANL");
    for (auto* c : {i2sMode, i2sBits, canRate}) connect(c, &QComboBox::activated, this, [this] { applyBus(); });
    auto* again = new QPushButton("自動判斷"); again->setToolTip(logic->real() ? "依目前的波形找出時脈並重新指定通道" : "依韌體目前的腳位設定重新指定通道"); connect(again, &QPushButton::clicked, this, [this] { chooseProtocol(); }); bb->addWidget(again); bb->addStretch(1); busBar->hide();
    bl->addLayout(bar); bl->addWidget(busBar); bl->addWidget(logic, 1);
}
void WavePanel::channelsChanged() { fillBusChannels(); applyBus(); }
void WavePanel::restart() { hold->setChecked(false); logic->clearCursors(); emit logic->followChanged(true); }
void WavePanel::tick() {
    if (logic->frozen() && logic->now() < logic->frozenPs) hold->setChecked(false);      // 重置、換韌體或重新擷取後時間歸零
    if (proto->currentIndex()) refreshFrames();
}

// ---------------------------------------------------------------- 協定解析
void WavePanel::fillBusChannels() {
    for (auto* c : busCh) {
        const QVariant old = c->currentData(); c->clear(); c->addItem("未接", -1);
        for (int n = 0; n < Simulator::Channels; n++) if (const auto& p = logic->probes()[size_t(n)].pin) c->addItem(logic->real() ? p->name() : QStringLiteral("CH%1 %2").arg(n).arg(p->name()), n);
        c->setCurrentIndex(std::max(0, old.isValid() ? c->findData(old) : 0));
    }
}
void WavePanel::chooseProtocol() {
    BusConfig c = config();
    const bool spi = c.proto == BusConfig::Spi, on = c.proto != BusConfig::None;
    const QStringList names = LogicView::lineNames(c.proto);
    for (int i = 0; i < 4; i++) { static_cast<QLabel*>(busLabel[i])->setText(names.value(i)); busLabel[i]->setVisible(i < names.size()); busCh[i]->setVisible(i < names.size()); }
    spiOnly->setVisible(spi); i2sOnly->setVisible(c.proto == BusConfig::I2s); canOnly->setVisible(c.proto == BusConfig::Can); busBar->setVisible(on); fillBusChannels();
    if (on) {
        std::array<int, 4> l; logic->guessBus(c, l);
        for (size_t i = 0; i < 4; i++) busCh[i]->setCurrentIndex(std::max(0, busCh[i]->findData(l[i])));
        if (c.proto == BusConfig::Can) canRate->setCurrentIndex(std::max(0, canRate->findData(c.baud)));
        const QSignalBlocker b(spiBits); if (spi) { spiMode->setCurrentIndex(c.mode); spiBits->setValue(c.bits); spiOrder->setCurrentIndex(c.lsbFirst); }
    }
    emit decoding(on);
    applyBus();
}
BusConfig WavePanel::config() const {
    BusConfig c; c.proto = BusConfig::Proto(proto->currentData().toInt());
    if (c.proto == BusConfig::Spi) { c.mode = spiMode->currentIndex(); c.bits = spiBits->value(); c.lsbFirst = spiOrder->currentIndex(); }
    if (c.proto == BusConfig::I2s) { c.mode = i2sMode->currentIndex(); c.bits = i2sBits->currentData().toInt(); }
    if (c.proto == BusConfig::Can) c.baud = canRate->currentData().toDouble();
    return c;
}
void WavePanel::applyBus() {
    const BusConfig c = config(); const int lines = int(LogicView::lineNames(c.proto).size());
    std::array<int, 4> l; for (int i = 0; i < 4; i++) l[size_t(i)] = i < lines ? busCh[i]->currentData().toInt() : -1;
    at = -1; found->clear();
    logic->setBus(c, l); frames->clear(); shownFrames = shownCount = 0; refreshFrames();
}
/// 解析清單:只加入新的傳輸,最多保留最近 2000 筆
void WavePanel::refreshFrames() {
    struct Row { double start, end; QString text; }; std::vector<Row> rows; bool redo = false, replace = false;
    logic->with([&](const LogicView::Source& m) {
        logic->feedBus(m);
        const BusDecoder& d = logic->bus(); size_t n = d.frames.size();
        if (logic->frozen()) n = size_t(std::partition_point(d.frames.begin(), d.frames.end(), [&](const BusFrame& f) { return double(f.end) <= logic->frozenPs; }) - d.frames.begin());
        redo = n < shownFrames || (shownFrames && n == shownFrames && d.frames[n - 1].count < shownCount);
        if (redo) shownFrames = shownCount = 0;
        if (!n || (n == shownFrames && d.frames[n - 1].count == shownCount)) return;
        size_t i = shownFrames; if (i && d.frames[i - 1].count != shownCount) { i--; replace = true; }      // 最後一筆可能還在增加
        if (n - i > 2000) { i = n - 2000; replace = false; redo = true; }
        for (; i < n; i++) rows.push_back({double(d.frames[i].start), double(d.frames[i].end), LogicView::frameText(d, d.frames[i])});
        shownFrames = n; shownCount = d.frames[n - 1].count;
    });
    if (redo) frames->clear();
    if (rows.empty()) return;
    auto* sb = frames->verticalScrollBar(); const bool stick = sb->value() >= sb->maximum() - 1;
    if (replace && frames->topLevelItemCount()) delete frames->takeTopLevelItem(frames->topLevelItemCount() - 1);
    QList<QTreeWidgetItem*> add;
    for (const Row& r : rows) { auto* it = new QTreeWidgetItem({LogicView::formatTime(r.start, 1e6), r.text}); it->setData(0, Qt::UserRole, r.start); it->setData(0, Qt::UserRole + 1, r.end); add << it; }
    frames->addTopLevelItems(add);
    while (frames->topLevelItemCount() > 2000) delete frames->takeTopLevelItem(0);
    if (stick) frames->scrollToBottom();
}

void WavePanel::exportTrace() {
    const QString f = QFileDialog::getSaveFileName(this, "匯出波形", "trace.vcd", "VCD 波形 (*.vcd);;CSV (*.csv)");
    if (f.isEmpty()) return;
    std::ofstream o(f.toStdWString(), std::ios::binary);
    std::vector<TraceChannel> chs; u64 end = 0;
    logic->with([&](const LogicView::Source& s) { end = s.safe; if (s.m) { chs = s.m->trace; end = s.m->nowPs(); } else for (const auto& p : logic->probes()) if (p.pin) chs.push_back(*s.channel(*p.pin)); });
    if (f.endsWith(".csv", Qt::CaseInsensitive)) writeCsv(o, chs); else writeVcd(o, chs, end);
    o.close();
    if (!o) emit notice("無法寫入 " + f, true); else emit message("已匯出 " + f);
}
bool WavePanel::find(int step) {
    const QString want = search->text().simplified(); const BusDecoder& d = logic->bus(); const qint64 n = qint64(d.frames.size());
    if (want.isEmpty() || !n) { found->setText(want.isEmpty() ? "" : "沒有資料"); return false; }
    if (at >= n) at = -1;
    for (qint64 k = 1; k <= n; k++) {
        const qint64 i = at < 0 ? (step > 0 ? k - 1 : n - k) : ((at + step * k) % n + n) % n; const BusFrame& f = d.frames[size_t(i)];
        if ((logic->frozen() && double(f.end) > logic->frozenPs) || !LogicView::frameText(d, f).simplified().contains(want, Qt::CaseInsensitive)) continue;
        at = i; const double a = double(f.start), b = double(f.end), pad = std::max((b - a) * 0.08, 1e6); logic->zoomTo(std::max(0.0, a - pad), b + pad);
        found->setText(QStringLiteral("第 %1 / %2 筆").arg(i + 1).arg(n)); frames->clearSelection();
        for (int r = frames->topLevelItemCount(); r-- > 0;) if (auto* it = frames->topLevelItem(r); it->data(0, Qt::UserRole).toDouble() == a) { frames->setCurrentItem(it); frames->scrollToItem(it); break; }
        return true;
    }
    found->setText("找不到"); return false;
}
