#include "lawindow.h"
#include "ui_lawindow.h"

#include <QCloseEvent>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimer>
#include <stdexcept>

// 與 lawindow.ui 下拉選單的項目順序相同
static constexpr std::array<int, 6> RatesMHz{1, 2, 4, 8, 12, 24};
static constexpr std::array<double, 5> BeforeSeconds{0, 1e-3, 1e-2, 0.1, 1};
static constexpr std::array<double, 6> AfterSeconds{0, 1e-3, 1e-2, 0.1, 1, 10};    // 0 = 直到停止

static const QString WindowName = QStringLiteral("實體 LA — 邏輯分析儀");
static const QString FileFilter = QStringLiteral("LA 記錄 (*.mcula)");

LaWindow::LaWindow(QWidget* parent) : QWidget(parent), ui(std::make_unique<Ui::LaWindow>()) {
    ui->setupUi(this);
    wave = ui->wave;
    framesPanel = ui->framesPanel;
    logic = wave->logic;
    run = ui->run;
    show8 = {ui->show1, ui->show2, ui->show3, ui->show4, ui->show5, ui->show6, ui->show7, ui->show8};
    rate = ui->rate;
    trigCh = ui->trigCh;
    tabs = ui->tabs;
    table = ui->table;
    state = ui->state;
    notice = ui->notice;
    device = ui->device;
    ports = ui->ports;

    notice->hide();
    ui->splitter->setStretchFactor(0, 1);
    ui->splitter->setSizes({860, 440});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);

    wave->setup(la, framesPanel);
    connectControls();
    updateTriggerControls();
    refreshDevice();
    refreshState();
    refreshMeasure();
    startTimers();
}

LaWindow::~LaWindow() = default;

void LaWindow::connectControls() {
    connect(run, &QPushButton::clicked, this, &LaWindow::startOrStop);
    connect(ui->openButton, &QPushButton::clicked, this, &LaWindow::chooseFileToOpen);
    connect(ui->saveButton, &QPushButton::clicked, this, &LaWindow::chooseFileToSave);
    connect(trigCh, &QComboBox::activated, this, &LaWindow::updateTriggerControls);
    for (int ch = 0; ch < RealLa::Channels; ch++) {
        connect(show8[size_t(ch)], &QPushButton::toggled, this, [this, ch](bool on) { setChannelVisible(ch, on); });
    }

    connect(&la, &RealLa::finished, this, &LaWindow::captureFinished);
    connect(wave, &WavePanel::notice, this, &LaWindow::setNotice);
    connect(wave, &WavePanel::message, this, [this](const QString& text) { setNotice(text, false); });
    connect(wave, &WavePanel::decoding, this, [this](bool on) {
        tabs->setCurrentWidget(on ? static_cast<QWidget*>(framesPanel) : ui->measureTab);
    });
}

void LaWindow::startTimers() {
    auto* fast = new QTimer(this);          // 波形
    connect(fast, &QTimer::timeout, this, [this] {
        if (isVisible() && la.capturing()) logic->update();
    });
    fast->start(33);

    auto* slow = new QTimer(this);          // 文字與清單
    connect(slow, &QTimer::timeout, this, [this] {
        if (!isVisible()) return;
        refreshState();
        wave->tick();
        ticks++;
        if (ticks % 3 == 0 && tabs->currentWidget() == ui->measureTab) refreshMeasure();
        if (ticks % 10 == 0) refreshDevice();
    });
    slow->start(200);
}

// ---------------------------------------------------------------- 擷取

void LaWindow::startOrStop() {
    if (la.capturing()) {
        la.stop();
    } else {
        wave->restart();
        setNotice({}, false);
        setWindowTitle(WindowName);
        firedPs = -1;
        la.start(RatesMHz[size_t(rate->currentIndex())] * 1'000'000, triggerSettings());
    }
    refreshState();
}

void LaWindow::captureFinished(const QString& error) {
    if (!error.isEmpty()) setNotice(error, true);
    refreshState();
    refreshDevice();
    if (firedPs >= 0) logic->fit();         // 有觸發:顯示觸發前後的全部波形
    wave->tick();
    refreshMeasure();
    logic->update();
}

void LaWindow::setChannelVisible(int ch, bool on) {
    Probe& probe = logic->laProbes[size_t(ch)];
    if (on) probe.pin = PinId{-1, ch};
    else probe = {};
    logic->channelsChanged();
    wave->channelsChanged();
}

RealLa::Trigger LaWindow::triggerSettings() const {
    RealLa::Trigger t;
    t.ch = trigCh->currentIndex() - 1;      // 第一項是「不使用」
    t.edge = RealLa::Trigger::Edge(ui->trigEdge->currentIndex());
    t.before = BeforeSeconds[size_t(ui->trigBefore->currentIndex())];
    t.after = AfterSeconds[size_t(ui->trigAfter->currentIndex())];
    return t;
}

void LaWindow::updateTriggerControls() {
    const bool on = trigCh->currentIndex() > 0;
    ui->trigEdge->setEnabled(on);
    ui->trigBefore->setEnabled(on);
    ui->trigAfter->setEnabled(on);
}

void LaWindow::closeEvent(QCloseEvent* e) {
    la.stop();
    QWidget::closeEvent(e);
}

// ---------------------------------------------------------------- 檔案

void LaWindow::chooseFileToOpen() {
    const QString file = QFileDialog::getOpenFileName(this, "開啟 LA 記錄", {}, FileFilter);
    if (!file.isEmpty()) openFile(file);
}

void LaWindow::chooseFileToSave() {
    const QString name = QDateTime::currentDateTime().toString("'LA_'yyyyMMdd_HHmmss'.mcula'");
    const QString file = QFileDialog::getSaveFileName(this, "儲存 LA 記錄", name, FileFilter);
    if (!file.isEmpty()) saveFile(file);
}

bool LaWindow::saveFile(const QString& path) {
    try {
        la.save(path);
    } catch (const std::exception& e) {
        setNotice("無法儲存:" + QString::fromUtf8(e.what()), true);
        return false;
    }
    setNotice("已儲存 " + path, false);
    return true;
}

bool LaWindow::openFile(const QString& path) {
    const QString name = QFileInfo(path).fileName();
    la.stop();
    try {
        la.open(path);
    } catch (const std::exception& e) {
        setNotice("無法開啟 " + name + ":" + QString::fromUtf8(e.what()), true);
        return false;
    }
    wave->restart();
    setNotice({}, false);
    setWindowTitle(name + " — 實體 LA");
    wave->channelsChanged();
    logic->fit();
    refreshState();
    wave->tick();
    refreshMeasure();
    return true;
}

// ---------------------------------------------------------------- 更新畫面

void LaWindow::setNotice(const QString& text, bool error) {
    notice->setText(text);
    notice->setVisible(!text.isEmpty());
    notice->setStyleSheet(error ? "background:#b3261e;color:white;font-weight:600" : "background:#2e5f3a;color:white");
}

void LaWindow::refreshState() {
    const bool capturing = la.capturing();
    run->setText(capturing ? "停止擷取" : "開始擷取");
    run->setShortcut(Qt::Key_F5);           // 換文字會清掉快速鍵
    rate->setEnabled(!capturing);

    bool waiting;
    double trigger;
    {
        auto lock = la.lock();
        waiting = la.armed;
        trigger = la.triggerPs;
    }
    if (capturing && trigger >= 0 && firedPs < 0) firedPs = trigger;

    const double now = logic->now();
    QString length = LogicView::formatTime(now, 1e10);
    if (trigger >= 0) length += ",觸發於 " + LogicView::formatTime(trigger);

    QString text;
    if (capturing) {
        if (now <= 0) text = "正在連接 LA…";
        else if (waiting) text = "等待觸發…";
        else text = "擷取中 " + length;
    } else {
        if (now <= 0) text = "尚未擷取";
        else if (waiting) text = "已停止,沒有發生觸發";
        else text = "已停止,共 " + length;
    }
    state->setText(text);
}

void LaWindow::refreshDevice() {
    const RealLa::Status s = RealLa::status();
    QString text;
    if (!s.found) {
        text = "未連線,請檢查 USB 線與 POW 燈";
    } else {
        text = s.where.isEmpty() ? QString("已連線") : "已連線於 " + s.where;
        if (!s.driver) text += ",沒有 WinUSB 驅動";
        else if (s.firmware) text += ",驅動正常,韌體已載入";
        else text += ",驅動正常,開始擷取時載入韌體";
    }
    device->setText("LA:" + text);
    device->setStyleSheet(s.found && s.driver ? "color:#2b8a3e;font-weight:600" : "color:#c92a2a;font-weight:600");

    const QStringList names = RealLa::comPorts();
    ports->setText("COM port:" + (names.isEmpty() ? QString("沒有") : names.join("、")) + " (LA 不使用 COM port)");
}

static QString frequencyText(double hz) {
    if (hz >= 1e6) return QString::number(hz / 1e6, 'f', 4) + " MHz";
    if (hz >= 1e3) return QString::number(hz / 1e3, 'f', 4) + " kHz";
    return QString::number(hz, 'f', 3) + " Hz";
}

/// 最小與最大值顯示起來相同時只寫一個
static QString rangeText(double minSeconds, double maxSeconds) {
    if (maxSeconds <= 0) return "—";
    const QString low = LogicView::formatTime(minSeconds * 1e12);
    const QString high = LogicView::formatTime(maxSeconds * 1e12);
    return low == high ? low : low + " ~ " + high;
}

/// 有 A、B 兩個游標時量測兩者之間,否則為最近的記錄
void LaWindow::refreshMeasure() {
    constexpr size_t MaxEdges = 200'000;    // 避免記錄很長時畫面停頓
    const double a = logic->cursorPs(0);
    const double b = logic->cursorPs(1);
    const bool betweenCursors = a >= 0 && b >= 0 && a != b;

    struct Row {
        QString name;
        Measure m;
    };
    std::vector<Row> rows;
    bool shortened = false;
    logic->with([&](const LogicView::Source& source) {
        for (const Probe& probe : logic->probes()) {
            if (!probe.pin) continue;
            const TraceChannel& channel = *source.channel(*probe.pin);
            u64 from = 0;
            u64 to = logic->frozen() ? u64(logic->frozenPs) : ~0ull;
            if (betweenCursors) {
                from = u64(std::min(a, b));
                to = u64(std::max(a, b));
            } else if (channel.edges.size() > MaxEdges) {
                from = channel.edges[channel.edges.size() - MaxEdges].ps;
                shortened = true;
            }
            rows.push_back({probe.pin->name(), measure(channel, from, to)});
        }
    });

    if (betweenCursors) ui->range->setText("量測範圍:游標 A 到 B");
    else if (shortened) ui->range->setText("量測範圍:每個通道最近的 20 萬個邊緣");
    else ui->range->setText("量測範圍:全部記錄。在波形上點一下放 A、Shift+點一下放 B,可只量其中一段");

    QStringList names;
    table->setRowCount(int(rows.size()));
    for (int row = 0; row < int(rows.size()); row++) {
        const Measure& m = rows[size_t(row)].m;
        names << rows[size_t(row)].name;
        const bool periodic = m.cycles > 0;
        const QStringList cells{
            periodic ? frequencyText(m.freq) : "—",
            periodic ? rangeText(m.minPeriod, m.maxPeriod) : "—",
            periodic ? QString::number(m.duty * 100, 'f', 2) + " %" : "—",
            rangeText(m.minHigh, m.maxHigh),
            rangeText(m.minLow, m.maxLow),
            QString::number(m.edges),
        };
        for (int col = 0; col < int(cells.size()); col++) {
            QTableWidgetItem* item = table->item(row, col);
            if (!item) {
                item = new QTableWidgetItem;
                table->setItem(row, col, item);
            }
            if (item->text() != cells[col]) item->setText(cells[col]);
        }
    }
    table->setVerticalHeaderLabels(names);
}
