#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QDateTime>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QMenu>
#include <QFileInfo>
#include <QFontDatabase>
#include <QMimeData>
#include <QScrollBar>
#include <QTimer>
#include <cstring>

// 與 mainwindow.ui 下拉選單的項目順序相同
static constexpr std::array<double, 5> Speeds{1, 0.1, 0.01, 0.001, 0};          // 0 = 不限制
static constexpr std::array<const char*, 4> LineEndings{"", "\r", "\n", "\r\n"};

/// 某一瞬間的 CPU 狀態:鎖定模擬器時一次複製完,之後慢慢顯示
struct MainWindow::CpuSnapshot {
    std::array<u32, 16> r;
    u32 msp, psp, xpsr, primask, basepri, faultmask, fpscr;
    std::array<u32, 32> fpu;
    int ipsr;                               // 處理中的例外編號;0 = 一般模式
    bool v7, fpuEnabled, sleeping;
    u64 ps;
    u32 hclk;
    std::string clockSource;
    std::vector<CallFrame> calls;
    std::vector<LogEntry> logs;
    size_t logKey = 0;                      // 診斷內容改變時跟著改變
};

MainWindow::MainWindow() : ui(std::make_unique<Ui::MainWindow>()) {
    ui->setupUi(this);
    board = ui->board;
    wave = ui->wave;
    logic = wave->logic;
    framesPanel = ui->framesPanel;
    serial = ui->serial;
    serialIn = ui->serialIn;
    notice = ui->notice;
    boards = ui->boards;
    analog = ui->analog;

    setupWidgets();
    connectActions();
    connectSimulator();
    startTimers();
    boardChanged();
}

MainWindow::~MainWindow() = default;

// ---------------------------------------------------------------- 初始化

/// Designer 無法設定的部分:等寬字型、分割比例、板子清單、資料來源
void MainWindow::setupWidgets() {
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    serial->setFont(mono);
    serialIn->setFont(mono);
    ui->regs->setFont(mono);
    notice->hide();

    ui->topSplitter->setStretchFactor(0, 3);
    ui->topSplitter->setStretchFactor(1, 1);
    ui->topSplitter->setSizes({900, 420});
    ui->mainSplitter->setStretchFactor(0, 3);
    ui->mainSplitter->setStretchFactor(1, 2);
    ui->mainSplitter->setSizes({560, 300});

    status = new QLabel;
    statusBar()->addPermanentWidget(status);

    for (const auto& b : boardList()) boards->addItem(QString::fromUtf8(b.name), QString::fromLatin1(b.id));

    board->setSimulator(sim);
    wave->setup(sim, framesPanel);
    setupCardMenu();
}

void MainWindow::setupCardMenu() {
    auto* menu = new QMenu(this);
    ui->sdButton->setMenu(menu);
    menu->addAction("選擇資料夾,把裡面的檔案當成卡片內容…", this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "選擇 SD 卡的內容", cardPath);
        if (!dir.isEmpty()) insertCard(dir);
    });
    menu->addAction("選擇整張卡的映像檔 (.img)…", this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, "選擇 SD 卡映像檔", cardPath, "SD 卡映像檔 (*.img *.bin);;所有檔案 (*)");
        if (!file.isEmpty()) insertCard(file);
    });
    menu->addSeparator();
    QAction* reload = menu->addAction("重新讀取內容", this, [this] { insertCard(cardPath); });
    QAction* save = menu->addAction("將目前內容存成映像檔…", this, &MainWindow::saveCard);
    QAction* eject = menu->addAction("退出 SD 卡", this, [this] { insertCard({}); });
    connect(menu, &QMenu::aboutToShow, this, [=, this] {
        for (QAction* a : {reload, save, eject}) a->setEnabled(!cardPath.isEmpty());
    });
}

void MainWindow::connectActions() {
    // 按鈕與快速鍵共用同一個動作
    ui->openButton->setDefaultAction(ui->actionOpen);
    ui->reloadButton->setDefaultAction(ui->actionReload);
    ui->demoButton->setDefaultAction(ui->actionDemo);
    ui->runButton->setDefaultAction(ui->actionRun);
    ui->stepButton->setDefaultAction(ui->actionStep);
    ui->resetButton->setDefaultAction(ui->actionReset);
    ui->laButton->setDefaultAction(ui->actionLa);

    connect(ui->actionOpen, &QAction::triggered, this, &MainWindow::chooseFirmware);
    connect(ui->actionReload, &QAction::triggered, this, [this] { openFile(path); });
    connect(ui->actionDemo, &QAction::triggered, this, &MainWindow::loadDemo);
    connect(ui->actionRun, &QAction::triggered, this, &MainWindow::runOrPause);
    connect(ui->actionStep, &QAction::triggered, this, [this] {
        showNotice({}, false);
        sim.step();
    });
    connect(ui->actionReset, &QAction::triggered, this, &MainWindow::reset);
    connect(ui->actionLa, &QAction::triggered, this, &MainWindow::showLaWindow);

    connect(boards, &QComboBox::activated, this, [this] {
        chosen = true;
        sim.setBoard(boards->currentData().toString().toStdString());
    });
    connect(ui->speed, &QComboBox::currentIndexChanged, this, [this](int i) { sim.setSpeed(Speeds[size_t(i)]); });
    connect(serialIn, &QLineEdit::returnPressed, this, &MainWindow::sendSerial);
    connect(ui->haltOnFault, &QCheckBox::toggled, this, [this](bool on) {
        sim.with([&](Machine& m) { m.haltOnFault = on; });
    });

    connect(board, &BoardView::resetClicked, this, &MainWindow::reset);
    connect(board, &BoardView::hint, this, [this](const QString& text) { statusBar()->showMessage(text); });
    connect(wave, &WavePanel::notice, this, &MainWindow::showNotice);
    connect(wave, &WavePanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, 5000); });
    connect(wave, &WavePanel::decoding, this, [this](bool on) {
        if (on) ui->tabs->setCurrentWidget(framesPanel);
    });
}

void MainWindow::connectSimulator() {
    connect(&sim, &Simulator::boardChanged, this, &MainWindow::boardChanged);
    connect(&sim, &Simulator::probesChanged, this, [this] { wave->channelsChanged(); });
    connect(&sim, &Simulator::runningChanged, this, [this](bool running) {
        ui->actionRun->setText(running ? "暫停" : "執行");
        updateActions();
    });
    connect(&sim, &Simulator::stopped, this, &MainWindow::simulationStopped);
    connect(&sim, &Simulator::wasReset, this, [this] {
        serial->clear();
        lastPs = 0;
        logic->clearCursors();
        refresh();
        refreshSlow();
    });
    connect(&keil, &KeilServer::connectionChanged, this, &MainWindow::keilConnectionChanged);
}

void MainWindow::startTimers() {
    auto* fast = new QTimer(this);
    connect(fast, &QTimer::timeout, this, [this] {
        if (sim.isRunning()) refresh();
    });
    fast->start(33);

    auto* slow = new QTimer(this);
    connect(slow, &QTimer::timeout, this, &MainWindow::refreshSlow);
    slow->start(200);
}

// ---------------------------------------------------------------- 使用者操作

void MainWindow::chooseFirmware() {
    const QString file = QFileDialog::getOpenFileName(this, "載入韌體", {}, "韌體 (*.elf *.axf *.hex *.ihex *.bin)");
    if (!file.isEmpty()) openFile(file);
}

bool MainWindow::openFile(const QString& file) {
    const QString name = QFileInfo(file).fileName();
    try {
        QFile in(file);
        if (!in.open(QIODevice::ReadOnly)) throw std::runtime_error(in.errorString().toStdString());
        load(in.readAll(), name);
    } catch (const std::exception& e) {
        showNotice(QStringLiteral("無法載入 %1:%2").arg(name, QString::fromUtf8(e.what())), true);
        return false;
    }
    path = file;
    updateActions();
    return true;
}

void MainWindow::loadDemo() {
    const BoardDef& def = boardDef(sim.board());
    QString name = "demo.elf";
    if (def.id == "l476g-disco") name = "demo_l476.elf";
    if (def.id == "f746g-disco") name = "demo_f746.elf";

    QFile file(":/" + name);
    if (!file.open(QIODevice::ReadOnly)) return;
    load(file.readAll(), name);
    path.clear();
    updateActions();

    // 還沒有接任何探針時,先接上示範用的腳位
    if (sim.freeChannel() == 0) {
        for (size_t i = 0; i < def.demoProbes.size(); i++) sim.connectProbe(int(i), def.demoProbes[i]);
    }
}

void MainWindow::load(const QByteArray& firmware, const QString& name) {
    const std::string other = sim.load(firmware, name, chosen);      // 韌體看起來屬於另一塊板子時傳回它的代號
    setWindowTitle(name + " — MCU 模擬器 (" + boards->currentText() + ")");

    firmwareName = name;
    QString text;
    if (!other.empty() && !chosen) {
        text = "已載入 " + name + ",並依韌體內容切換到 " + boards->currentText() + "。";
    } else if (!other.empty()) {
        const QString otherName = boards->itemText(boards->findData(QString::fromStdString(other)));
        text = "已載入 " + name + ",但這個韌體看起來是給 " + otherName + " 的;目前依您的選擇使用 " + boards->currentText() + "。";
    }
    if (!other.empty() && chosen) showNotice(text, false);
    else showSuccess(text.isEmpty() ? "已載入 " + name + "。" : text);

    serial->clear();
    logic->clearCursors();
    lastPs = 0;
    lastRegs.clear();
    updateActions();
    refresh();
    refreshSlow();
}

bool MainWindow::insertCard(const QString& source) {
    QString text;
    try {
        std::shared_ptr<SdCard> card;
        if (!source.isEmpty()) card = SdCard::open(source.toStdWString());
        if (card && QFileInfo(source).isDir()) text = QStringLiteral("SD 卡已插入:%1 個檔案,容量 %2 MB。韌體寫入的資料不會改動原資料夾。").arg(card->files).arg(card->disk.size() >> 20);
        else if (card) text = QStringLiteral("SD 卡已插入:容量 %1 MB。韌體寫入的資料不會改動原映像檔。").arg(card->disk.size() >> 20);
        else text = "SD 卡已退出。";
        sim.insertCard(card);
    } catch (const std::exception& e) {
        showNotice("無法插入 SD 卡:" + QString::fromUtf8(e.what()), true);
        return false;
    }
    cardPath = source;
    ui->sdButton->setText(source.isEmpty() ? "SD 卡" : "SD 卡:" + QFileInfo(source).fileName());
    showSuccess(text);
    return true;
}

void MainWindow::saveCard() {
    const QString file = QFileDialog::getSaveFileName(this, "儲存 SD 卡內容", "sdcard.img", "SD 卡映像檔 (*.img)");
    if (file.isEmpty()) return;
    try {
        sim.saveCard(file.toStdWString());
        statusBar()->showMessage("已儲存 " + file, 5000);
    } catch (const std::exception& e) {
        showNotice(QString::fromUtf8(e.what()), true);
    }
}

void MainWindow::runOrPause() {
    if (sim.isRunning()) {
        sim.pause();
    } else {
        showNotice({}, false);
        sim.start();
    }
}

void MainWindow::reset() {
    if (!sim.debugged()) showNotice({}, false);
    sim.reset();
}

void MainWindow::sendSerial() {
    const QByteArray bytes = serialIn->text().toUtf8() + LineEndings[size_t(ui->eol->currentIndex())];
    const std::string port = ui->port->currentText().toStdString();
    sim.with([&](Machine& m) {
        for (Usart* u : m.usarts) {
            if (u->name == port) m.sendUart(*u, {bytes.begin(), bytes.end()});
        }
    });
    serialIn->clear();
    if (!sim.isRunning()) showNotice("資料已排入接收佇列,按「執行」後韌體才會收到。", false);
}

void MainWindow::showLaWindow() {
    lab.show();
    lab.setWindowState(lab.windowState() & ~Qt::WindowMinimized);
    lab.raise();
    lab.activateWindow();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    const QList<QUrl> urls = e->mimeData()->urls();
    if (!urls.isEmpty()) openFile(urls.first().toLocalFile());
}

void MainWindow::closeEvent(QCloseEvent* e) {
    lab.close();
    QMainWindow::closeEvent(e);
}

// ---------------------------------------------------------------- 模擬器狀態改變

/// 換板後更新與開發板有關的元件
void MainWindow::boardChanged() {
    firmwareName.clear();
    const BoardDef& def = boardDef(sim.board());
    statusBar()->clearMessage();
    if (!logic->follow) emit logic->followChanged(true);
    boards->setCurrentIndex(boards->findData(QString::fromStdString(def.id)));
    setWindowTitle("MCU 模擬器 — " + boards->currentText());

    ui->port->clear();
    sim.with([&](Machine& m) {
        m.haltOnFault = ui->haltOnFault->isChecked();
        for (Usart* u : m.usarts) ui->port->addItem(QString::fromStdString(u->name));
    });
    ui->port->setCurrentText(def.id == "f746g-disco" ? "USART1" : "USART2");    // 接到 ST-LINK 虛擬序列埠的那一個
    buildAnalogPage();
    ui->sdButton->setVisible(def.id == "f746g-disco");             // 只有這塊板子有 microSD 插槽

    serial->clear();
    showNotice({}, false);
    logic->clearCursors();
    ui->diag->clear();
    lastPs = 0;
    lastRegs.clear();
    lastDiagKey = 0;
    updateActions();
    refresh();
    refreshSlow();
}

/// 「類比輸入」分頁:每塊板子的 ADC 腳位不同,所以由程式建立
void MainWindow::buildAnalogPage() {
    struct Input {
        QString name, label;
    };
    const BoardDef& def = boardDef(sim.board());
    std::vector<Input> inputs;
    double vref = 3.3;
    sim.with([&](Machine& m) {
        vref = m.vref;
        for (const auto& a : m.analogInputs) {
            const PinId id{a.port, a.pin};
            const auto pin = std::find_if(def.pins.begin(), def.pins.end(), [&](const auto& p) { return p.id == id; });
            if (pin == def.pins.end()) continue;    // 這塊板子沒有接出來

            const QString pinName = id.name();
            const QString name = QString::fromStdString(a.name);
            QString label = name + " (" + pinName + ")";
            if (name == pinName) label = pin->label == pinName ? pinName : pin->label + " (" + pinName + ")";
            inputs.push_back({name, label});
        }
    });

    auto* page = new QWidget;
    auto* grid = new QGridLayout(page);
    grid->addWidget(new QLabel("設定外部接到 ADC 腳位的電壓"), 0, 0, 1, 3);
    int row = 1;
    for (const Input& in : inputs) {
        auto* slider = new QSlider(Qt::Horizontal);     // 單位 0.01 V
        slider->setRange(0, int(vref * 100 + 0.5));
        slider->setObjectName(in.name);
        auto* value = new QLabel("0.00 V");
        value->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        connect(slider, &QSlider::valueChanged, this, [this, name = in.name.toStdString(), value](int x) {
            const double volts = x / 100.0;
            value->setText(QString::number(volts, 'f', 2) + " V");
            sim.with([&](Machine& m) { m.setAnalog(name, volts); });
        });
        grid->addWidget(new QLabel(in.label), row, 0);
        grid->addWidget(slider, row, 1);
        grid->addWidget(value, row, 2);
        row++;
    }
    grid->setRowStretch(row, 1);
    analog->setWidget(page);
}

void MainWindow::simulationStopped(const QString& reason, bool error) {
    const bool keilShowsIt = keil.connected() && !error;
    if (!reason.isEmpty() && !keilShowsIt) showNotice(reason, error);

    if (!sim.debugged()) {
        refresh();
        refreshSlow();
    } else if (!redrawPending) {            // Keil 可能連續單步數千次:合併重畫
        redrawPending = true;
        QTimer::singleShot(25, this, [this] {
            redrawPending = false;
            refresh();
            refreshSlow();
        });
    }
}

void MainWindow::keilConnectionChanged(bool connected) {
    if (connected) {
        path.clear();
        setWindowTitle("Keil 除錯中 — MCU 模擬器 (" + boards->currentText() + ")");
        firmwareName.clear();                                       // 韌體改由 Keil 寫入
        showNotice("由 Keil µVision 控制中:請在 Keil 執行、單步與設定中斷點。", false);
    } else {
        setWindowTitle("MCU 模擬器 — " + boards->currentText());
        showNotice({}, false);
    }
    updateActions();
}

/// Keil 控制中只保留「暫停」與「重置」:其餘動作會讓 Keil 看到的狀態與模擬器不一致
void MainWindow::updateActions() {
    const bool free = !sim.debugged();
    const bool running = sim.isRunning();
    const bool loaded = sim.loaded();
    ui->actionRun->setEnabled(loaded && (free || running));
    ui->actionStep->setEnabled(loaded && free && !running);
    ui->actionReset->setEnabled(loaded);
    ui->actionOpen->setEnabled(free);
    ui->actionDemo->setEnabled(free);
    ui->actionReload->setEnabled(free && !path.isEmpty());
    boards->setEnabled(free);
    setAcceptDrops(free);
}

// ---------------------------------------------------------------- 更新畫面

void MainWindow::showNotice(const QString& text, bool error) {
    notice->setText(text);
    notice->setVisible(!text.isEmpty());
    notice->setStyleSheet(error ? "background:#b3261e;color:white;font-weight:600" : "background:#6b4a00;color:white");
}

void MainWindow::showSuccess(const QString& text) {
    if (sim.isRunning()) {                                          // 執行中不佔用畫面
        showNotice({}, false);
        statusBar()->showMessage(text, 8000);
        return;
    }
    showNotice("✔ " + text + (sim.loaded() ? "按「執行」(F5) 開始。" : ""), false);
    notice->setStyleSheet("background:#1e6b34;color:white;font-weight:600");
}

void MainWindow::refresh() {
    board->refresh();
    logic->update();

    const QByteArray received = sim.takeUart();
    if (received.isEmpty()) return;
    QScrollBar* bar = serial->verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum() - 2;    // 使用者往上看時不要自動捲動
    QTextCursor cursor(serial->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(QString::fromUtf8(received).remove('\r'));
    if (atBottom) bar->setValue(bar->maximum());
}

void MainWindow::refreshSlow() {
    wave->tick();
    const CpuSnapshot s = takeSnapshot();
    showStatus(s);
    showCpu(s);
    showDiagnostics(s);
}

MainWindow::CpuSnapshot MainWindow::takeSnapshot() {
    return sim.with([](Machine& m) {
        CpuSnapshot s;
        std::copy(m.cpu.r, m.cpu.r + 16, s.r.begin());
        std::copy(m.cpu.s.begin(), m.cpu.s.end(), s.fpu.begin());
        s.msp = m.cpu.msp();
        s.psp = m.cpu.psp();
        s.xpsr = m.cpu.xpsr();
        s.ipsr = m.cpu.ipsr;
        s.primask = m.cpu.primask;
        s.basepri = m.cpu.basepri;
        s.faultmask = m.cpu.faultmask;
        s.fpscr = m.cpu.fpscr;
        s.v7 = m.cpu.v7;
        s.fpuEnabled = m.cpu.v7 && (m.cpu.cpacr >> 20 & 3) == 3;
        s.sleeping = m.cpu.sleeping;
        s.calls = m.cpu.calls;
        s.ps = m.nowPs();
        s.hclk = m.rcc->hclk;
        s.clockSource = m.rcc->source;
        for (const auto& [key, entry] : m.logs) {
            s.logs.push_back(entry);
            s.logKey += size_t(entry.count) + 1000003;
        }
        return s;
    });
}

void MainWindow::showStatus(const CpuSnapshot& s) {
    // 模擬時間與實際時間的比例,取平均避免數字跳動
    const qint64 wallMs = QDateTime::currentMSecsSinceEpoch();
    if (sim.isRunning() && lastPs && wallMs > lastWallMs && s.ps >= lastPs) {
        const double now = double(s.ps - lastPs) / 1e9 / double(wallMs - lastWallMs);
        ratio = ratio * 0.6 + now * 0.4;
    }
    lastPs = s.ps;
    lastWallMs = wallMs;

    if (!sim.loaded()) {
        status->setText("尚未載入韌體");
        return;
    }
    QString state = "已暫停";
    if (sim.isRunning()) state = "執行中";
    else if (s.sleeping) state = "已暫停(休眠中)";

    QString text = QStringLiteral("%1%2   %3 %4 MHz   模擬時間 %5")
                       .arg(firmwareName.isEmpty() ? QString() : firmwareName + "   ", state, QString::fromStdString(s.clockSource))
                       .arg(s.hclk / 1e6)
                       .arg(LogicView::formatTime(double(s.ps)));
    if (sim.isRunning()) text += QStringLiteral("   %1×").arg(ratio, 0, 'f', 2);
    status->setText(text);
}

static QString hex(u32 v) {
    return QString::fromStdString(hex8(v));
}

/// 位址轉成「函式+偏移」;沒有符號時顯示數字
QString MainWindow::addressText(u32 address) const {
    const std::string symbol = sim.image.at(address);
    return (symbol.empty() ? "0x" + hex(address) : QString::fromStdString(symbol)).toHtmlEscaped();
}

void MainWindow::showCpu(const CpuSnapshot& s) {
    static constexpr std::array<const char*, 16> Names{"R0", "R1", "R2",  "R3",  "R4",  "R5", "R6", "R7",
                                                       "R8", "R9", "R10", "R11", "R12", "SP", "LR", "PC"};
    constexpr int MaxCalls = 15;

    QString t = "<table cellspacing=3>";
    for (size_t i = 0; i < 16; i += 2) {
        t += QStringLiteral("<tr><td>%1</td><td>%2&nbsp;&nbsp;</td><td>%3</td><td>%4</td></tr>")
                 .arg(QLatin1String(Names[i]), hex(s.r[i]), QLatin1String(Names[i + 1]), hex(s.r[i + 1]));
    }
    t += QStringLiteral("<tr><td>MSP</td><td>%1</td><td>PSP</td><td>%2</td></tr></table>").arg(hex(s.msp), hex(s.psp));

    QString flags;
    for (int i = 0; i < 4; i++) flags += (s.xpsr >> (31 - i) & 1) ? "NZCV"[i] : '-';
    t += QStringLiteral("<p>旗標 %1&nbsp;&nbsp;PRIMASK %2").arg(flags).arg(s.primask);
    if (s.v7) {
        t += QStringLiteral("&nbsp;&nbsp;BASEPRI %1&nbsp;&nbsp;FAULTMASK %2")
                 .arg(s.basepri, 2, 16, QLatin1Char('0'))
                 .arg(s.faultmask);
    }
    t += "<br>" + (s.ipsr ? QStringLiteral("例外處理中:編號 %1").arg(s.ipsr) : QString("一般模式 (Thread)")) + "</p>";

    t += "<p><b>呼叫堆疊</b><br>" + addressText(s.r[15]);
    int shown = 0;
    for (auto call = s.calls.rbegin(); call != s.calls.rend() && shown < MaxCalls; ++call, ++shown) {
        t += "<br>" + addressText(call->ret);
        if (call->exc) t += QStringLiteral(" ← 例外 %1").arg(call->exc);
    }
    t += "</p>";

    if (s.fpuEnabled) {
        t += "<p><b>FPU</b>&nbsp;&nbsp;FPSCR " + hex(s.fpscr) + "</p><table cellspacing=3>";
        for (size_t i = 0; i < s.fpu.size(); i++) {
            float value;
            std::memcpy(&value, &s.fpu[i], sizeof value);
            if (i % 2 == 0) t += "<tr>";
            t += QStringLiteral("<td>S%1</td><td>%2&nbsp;&nbsp;</td>").arg(i).arg(double(value), 0, 'g', 7);
            if (i % 2 == 1) t += "</tr>";
        }
        t += "</table>";
    }

    if (t == lastRegs) return;              // 沒有改變時不重設,才能選取文字
    lastRegs = t;
    ui->regs->setText(t);
}

void MainWindow::showDiagnostics(const CpuSnapshot& s) {
    if (s.logKey == lastDiagKey && ui->diag->count()) return;
    lastDiagKey = s.logKey;
    ui->diag->clear();
    for (const LogEntry& entry : s.logs) {
        QString text = QStringLiteral("%1\n%2,於 %3")
                           .arg(QString::fromStdString(entry.msg), LogicView::formatTime(double(entry.ps)), addressText(entry.pc));
        if (entry.count > 1) text += QStringLiteral(",共 %1 次").arg(entry.count);
        auto* item = new QListWidgetItem(text);
        if (entry.error) item->setForeground(QColor("#d03a30"));
        ui->diag->addItem(item);
    }
    if (s.logs.empty()) ui->diag->addItem("目前沒有問題。韌體設定有誤或使用未支援的功能時,會列在這裡。");
}
