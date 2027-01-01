#include "mainwindow.h"
#include <QtWidgets>
#include <fstream>

MainWindow::MainWindow() {
    setAcceptDrops(true);
    board = new BoardView(sim);

    // ---- 工具列 ----
    auto* tb = addToolBar("控制"); tb->setMovable(false); tb->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto act = [&](const QString& t, QKeySequence k, auto fn) { auto* a = tb->addAction(t); if (!k.isEmpty()) { a->setShortcut(k); a->setToolTip(t + " (" + k.toString() + ")"); } connect(a, &QAction::triggered, this, fn); return a; };
    boards = new QComboBox; boards->setToolTip("開發板;選擇後固定使用這塊板子;未選擇時依韌體自動切換");
    for (const auto& b : boardList()) boards->addItem(QString::fromUtf8(b.name), QString::fromLatin1(b.id));
    tb->addWidget(new QLabel(" 開發板 ")); tb->addWidget(boards); tb->addSeparator();
    connect(boards, &QComboBox::activated, this, [this] { chosen = true; sim.setBoard(boards->currentData().toString().toStdString()); });
    connect(&sim, &Simulator::boardChanged, this, &MainWindow::boardChanged);
    aOpen = act("載入韌體…", QKeySequence::Open, [this] { const QString f = QFileDialog::getOpenFileName(this, "載入韌體", {}, "韌體 (*.elf *.axf *.hex *.ihex *.bin)"); if (!f.isEmpty()) openFile(f); });
    aReload = act("重新讀取", QKeySequence("Ctrl+R"), [this] { openFile(path); }); aReload->setEnabled(false);
    aDemo = act("示範韌體", {}, [this] { loadDemo(); });
    tb->addSeparator();
    aRun = act("執行", QKeySequence("F5"), [this] { if (sim.isRunning()) sim.pause(); else { showNotice({}, false); sim.start(); } });
    aStep = act("單步", QKeySequence("F10"), [this] { showNotice({}, false); sim.step(); });
    auto reset = [this] { if (!sim.debugged()) showNotice({}, false); sim.reset(); };
    aReset = act("重置", QKeySequence("Ctrl+Shift+R"), reset);
    connect(board, &BoardView::resetClicked, this, reset);
    tb->addSeparator();
    tb->addWidget(new QLabel(" 速度 "));
    auto* speed = new QComboBox;
    for (auto [t, v] : {std::pair{"即時", 1.0}, {"1/10", 0.1}, {"1/100", 0.01}, {"1/1000", 0.001}, {"最快", 0.0}}) speed->addItem(QString::fromUtf8(t), v);
    connect(speed, &QComboBox::currentIndexChanged, this, [this, speed] { sim.setSpeed(speed->currentData().toDouble()); });
    tb->addWidget(speed);
    tb->addSeparator(); act("實體 LA…", {}, [this] { lab.show(); lab.setWindowState(lab.windowState() & ~Qt::WindowMinimized); lab.raise(); lab.activateWindow(); })->setToolTip("開啟獨立視窗,以接在 USB 上的邏輯分析儀量測實體訊號");

    // ---- 右側分頁 ----
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    tabs = new QTabWidget; tabs->setMinimumWidth(300);
    auto* ser = new QWidget; auto* sl = new QVBoxLayout(ser);
    serial = new QPlainTextEdit; serial->setReadOnly(true); serial->setFont(mono); serial->setMaximumBlockCount(5000); serial->setPlaceholderText("韌體由 USART1 / USART2 或 semihosting 送出的文字會顯示在這裡");
    serialIn = new QLineEdit; serialIn->setFont(mono); serialIn->setPlaceholderText("輸入後按 Enter 傳送");
    port = new QComboBox; eol = new QComboBox;
    eol->addItem("無行尾", ""); eol->addItem("CR", "\r"); eol->addItem("LF", "\n"); eol->addItem("CRLF", "\r\n");
    auto* row = new QHBoxLayout; row->addWidget(port); row->addWidget(serialIn, 1); row->addWidget(eol);
    sl->addWidget(serial, 1); sl->addLayout(row);
    connect(serialIn, &QLineEdit::returnPressed, this, [this] {
        const QByteArray b = (serialIn->text() + eol->currentData().toString()).toUtf8();
        sim.with([&](Machine& m) { for (Usart* u : m.usarts) if (u->name == port->currentText().toStdString()) m.sendUart(*u, {b.begin(), b.end()}); });
        serialIn->clear();
        if (!sim.isRunning()) showNotice("資料已排入接收佇列,按「執行」後韌體才會收到。", false);
    });
    tabs->addTab(ser, "序列埠");

    auto* cpu = new QWidget; auto* cl = new QVBoxLayout(cpu);
    regs = new QLabel; regs->setFont(mono); regs->setAlignment(Qt::AlignTop | Qt::AlignLeft); regs->setTextInteractionFlags(Qt::TextSelectableByMouse); regs->setTextFormat(Qt::RichText);
    auto* sc = new QScrollArea; sc->setWidget(regs); sc->setWidgetResizable(true); sc->setFrameShape(QFrame::NoFrame);
    auto* halt = new QCheckBox("發生嚴重錯誤 (HardFault) 時暫停"); halt->setChecked(true);
    connect(halt, &QCheckBox::toggled, this, [this](bool on) { haltOnFault = on; sim.with([&](Machine& m) { m.haltOnFault = on; }); });
    cl->addWidget(sc, 1); cl->addWidget(halt);
    tabs->addTab(cpu, "CPU");

    analog = new QScrollArea; analog->setWidgetResizable(true); analog->setFrameShape(QFrame::NoFrame);
    tabs->addTab(analog, "類比輸入");
    diag = new QListWidget; diag->setWordWrap(true); diag->setSelectionMode(QAbstractItemView::NoSelection);
    tabs->addTab(diag, "診斷");

    wave = new WavePanel(new LogicView(sim)); logic = wave->logic; connect(wave, &WavePanel::notice, this, &MainWindow::showNotice);
    connect(wave, &WavePanel::message, this, [this](const QString& s) { statusBar()->showMessage(s, 5000); }); connect(wave, &WavePanel::decoding, this, [this](bool on) { if (on) tabs->setCurrentWidget(wave->framesBox); });
    connect(&sim, &Simulator::probesChanged, this, [this] { wave->channelsChanged(); });
    tabs->addTab(wave->framesBox, "協定解析");

    auto* top = new QSplitter(Qt::Horizontal); top->addWidget(board); top->addWidget(tabs); top->setStretchFactor(0, 3); top->setStretchFactor(1, 1); top->setSizes({900, 420});
    auto* split = new QSplitter(Qt::Vertical); split->addWidget(top); split->addWidget(wave); split->setStretchFactor(0, 3); split->setStretchFactor(1, 2); split->setSizes({560, 300});
    notice = new QLabel; notice->setWordWrap(true); notice->setMargin(7); notice->hide(); notice->setTextFormat(Qt::PlainText);
    auto* central = new QWidget; auto* v = new QVBoxLayout(central); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0); v->addWidget(notice); v->addWidget(split, 1);
    setCentralWidget(central);
    status = new QLabel; statusBar()->addPermanentWidget(status);
    connect(board, &BoardView::hint, this, [this](const QString& s) { statusBar()->showMessage(s); });

    // ---- 更新 ----
    connect(&sim, &Simulator::runningChanged, this, [this](bool r) { aRun->setText(r ? "暫停" : "執行"); updateActions(); });
    connect(&sim, &Simulator::stopped, this, [this](const QString& s, bool err) { if (!s.isEmpty() && !(keil.connected() && !err)) showNotice(s, err);
        if (!sim.debugged()) { refresh(); refreshSlow(); }
        else if (!redraw) { redraw = true; QTimer::singleShot(25, this, [this] { redraw = false; refresh(); refreshSlow(); }); }   // Keil 可能連續單步數千次:合併重畫
    });
    auto* fast = new QTimer(this); connect(fast, &QTimer::timeout, this, [this] { if (sim.isRunning()) refresh(); }); fast->start(33);
    auto* slow = new QTimer(this); connect(slow, &QTimer::timeout, this, [this] { refreshSlow(); }); slow->start(200);
    connect(&keil, &KeilServer::connectionChanged, this, [this](bool on) {
        if (on) { path.clear(); setWindowTitle("Keil 除錯中 — MCU 模擬器 (" + boards->currentText() + ")"); }
        else setWindowTitle("MCU 模擬器 — " + boards->currentText());
        showNotice(on ? "由 Keil µVision 控制中:請在 Keil 執行、單步與設定中斷點。" : "", false);
        updateActions();
    });
    connect(&sim, &Simulator::wasReset, this, [this] { serial->clear(); lastPs = 0; logic->clearCursors(); refresh(); refreshSlow(); });
    boardChanged();
    resize(1360, 900);
}

/// 換板後更新與開發板有關的元件
void MainWindow::boardChanged() {
    const BoardDef& d = boardDef(sim.board());
    statusBar()->clearMessage();
    if (!logic->follow) emit logic->followChanged(true);
    boards->setCurrentIndex(boards->findData(QString::fromStdString(d.id)));
    setWindowTitle("MCU 模擬器 — " + boards->currentText());
    port->clear();
    struct In { QString name, label; }; std::vector<In> ins; double vref = 3.3;
    sim.with([&](Machine& m) {
        m.haltOnFault = haltOnFault; vref = m.vref;
        for (Usart* u : m.usarts) port->addItem(QString::fromStdString(u->name));
        for (const auto& a : m.analogInputs) {
            const PinId id{a.port, a.pin}; const QString pin = id.name(), name = QString::fromStdString(a.name);
            for (const auto& p : d.pins) if (p.id == id) { ins.push_back({name, name == pin ? (p.label == pin ? pin : p.label + " (" + pin + ")") : name + " (" + pin + ")"}); break; }
        }
    });
    port->setCurrentText(d.id == "f746g-disco" ? "USART1" : "USART2");      // 接到 ST-LINK 虛擬序列埠的那一個
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto* an = new QWidget; auto* al = new QGridLayout(an); int row = 0;
    al->addWidget(new QLabel("設定外部接到 ADC 腳位的電壓"), row++, 0, 1, 3);
    for (const In& in : ins) {
        auto* s = new QSlider(Qt::Horizontal); s->setRange(0, int(vref * 100 + .5)); auto* v = new QLabel("0.00 V"); v->setFont(mono); s->setObjectName(in.name);
        connect(s, &QSlider::valueChanged, this, [this, name = in.name.toStdString(), v](int x) { v->setText(QString::number(x / 100.0, 'f', 2) + " V"); sim.with([&](Machine& m) { m.setAnalog(name, x / 100.0); }); });
        al->addWidget(new QLabel(in.label), row, 0); al->addWidget(s, row, 1); al->addWidget(v, row++, 2);
    }
    al->setRowStretch(row, 1); analog->setWidget(an);
    updateActions();
    serial->clear(); showNotice({}, false); logic->clearCursors(); lastPs = 0; lastRegs.clear(); diagKey = 0; diag->clear();
    refresh(); refreshSlow();
}

/// Keil 控制中只保留「暫停」:其餘動作會讓 Keil 看到的狀態與模擬器不一致
void MainWindow::updateActions() {
    const bool free = !sim.debugged(), run = sim.isRunning(), ok = sim.loaded();
    aRun->setEnabled(ok && (free || run)); aStep->setEnabled(ok && free && !run); aReset->setEnabled(ok);
    aOpen->setEnabled(free); aDemo->setEnabled(free); aReload->setEnabled(free && !path.isEmpty()); boards->setEnabled(free); setAcceptDrops(free);
}
void MainWindow::showNotice(const QString& s, bool error) {
    notice->setText(s); notice->setVisible(!s.isEmpty());
    notice->setStyleSheet(error ? "background:#b3261e;color:white;font-weight:600" : "background:#6b4a00;color:white");
}
void MainWindow::load(const QByteArray& d, const QString& name) {
    const std::string other = sim.load(d, name, chosen);
    setWindowTitle(name + " — MCU 模擬器 (" + boards->currentText() + ")");
    serial->clear(); showNotice(other.empty() ? QString() : !chosen ? "已依韌體內容切換到 " + boards->currentText()
        : "這個韌體看起來是給 " + boards->itemText(boards->findData(QString::fromStdString(other))) + " 的;目前依您的選擇使用 " + boards->currentText() + "。", false); logic->clearCursors(); lastPs = 0; lastRegs.clear();
    updateActions();
    refresh(); refreshSlow();
}
bool MainWindow::openFile(const QString& f) {
    QFile in(f);
    try {
        if (!in.open(QIODevice::ReadOnly)) throw std::runtime_error(in.errorString().toStdString());
        load(in.readAll(), QFileInfo(f).fileName());
        path = f; updateActions();
        return true;
    } catch (const std::exception& e) { showNotice(QStringLiteral("無法載入 %1:%2").arg(QFileInfo(f).fileName(), QString::fromUtf8(e.what())), true); return false; }
}
void MainWindow::loadDemo() {
    const BoardDef& d = boardDef(sim.board());
    const QString name = d.id == "l476g-disco" ? "demo_l476.elf" : d.id == "f746g-disco" ? "demo_f746.elf" : "demo.elf";
    QFile f(":/" + name);
    if (!f.open(QIODevice::ReadOnly)) return;
    load(f.readAll(), name); path.clear(); updateActions();
    if (sim.freeChannel() == 0) for (size_t i = 0; i < d.demoProbes.size(); i++) sim.connectProbe(int(i), d.demoProbes[i]);
}
void MainWindow::refresh() {
    board->refresh();
    logic->update();
    const QByteArray b = sim.takeUart();
    if (!b.isEmpty()) {
        auto* sb = serial->verticalScrollBar(); const bool stick = sb->value() >= sb->maximum() - 2;
        QTextCursor c(serial->document()); c.movePosition(QTextCursor::End); c.insertText(QString::fromUtf8(b).remove('\r'));
        if (stick) sb->setValue(sb->maximum());
    }
}
void MainWindow::refreshSlow() {
    wave->tick();
    struct Snap { u32 r[16], msp, psp, xpsr, primask, basepri, faultmask, fpscr, fp[32]; int ipsr; bool v7, fpOn; u64 ps; u32 hclk; std::string src; bool sleeping; std::vector<CallFrame> calls; std::vector<LogEntry> logs; size_t key = 0; };
    const Snap s = sim.with([](Machine& m) {
        Snap x; std::copy(m.cpu.r, m.cpu.r + 16, x.r); x.msp = m.cpu.msp(); x.psp = m.cpu.psp(); x.xpsr = m.cpu.xpsr(); x.primask = m.cpu.primask; x.ipsr = m.cpu.ipsr;
        x.v7 = m.cpu.v7; x.basepri = m.cpu.basepri; x.faultmask = m.cpu.faultmask; x.fpscr = m.cpu.fpscr; x.fpOn = m.cpu.v7 && (m.cpu.cpacr >> 20 & 3) == 3; std::copy(m.cpu.s.begin(), m.cpu.s.end(), x.fp);
        x.ps = m.nowPs(); x.hclk = m.rcc->hclk; x.src = m.rcc->source; x.sleeping = m.cpu.sleeping; x.calls = m.cpu.calls;
        for (const auto& [k, l] : m.logs) { x.logs.push_back(l); x.key += size_t(l.count) + 1000003; }
        return x;
    });
    const qint64 wall = QDateTime::currentMSecsSinceEpoch();
    if (sim.isRunning() && lastPs && wall > lastWall && s.ps >= lastPs) ratio = ratio * 0.6 + double(s.ps - lastPs) / 1e9 / double(wall - lastWall) * 0.4;
    lastPs = s.ps; lastWall = wall;
    status->setText(!sim.loaded() ? "尚未載入韌體" : QStringLiteral("%1   %2 %3 MHz   模擬時間 %4%5").arg(sim.isRunning() ? "執行中" : s.sleeping ? "已暫停(休眠中)" : "已暫停", QString::fromStdString(s.src)).arg(s.hclk / 1e6).arg(LogicView::formatTime(double(s.ps)), sim.isRunning() ? QStringLiteral("   %1×").arg(ratio, 0, 'f', 2) : ""));

    auto hx = [](u32 v) { return QString::fromStdString(hex8(v)); };
    auto where = [&](u32 a) { const std::string n = sim.image.at(a); return (n.empty() ? "0x" + hx(a) : QString::fromStdString(n)).toHtmlEscaped(); };
    QString t = "<table cellspacing=3>";
    for (int i = 0; i < 16; i += 2) {
        static const char* n[] = {"R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "R8", "R9", "R10", "R11", "R12", "SP", "LR", "PC"};
        t += QStringLiteral("<tr><td>%1</td><td>%2&nbsp;&nbsp;</td><td>%3</td><td>%4</td></tr>").arg(QLatin1String(n[i]), hx(s.r[i]), QLatin1String(n[i + 1]), hx(s.r[i + 1]));
    }
    t += QStringLiteral("<tr><td>MSP</td><td>%1</td><td>PSP</td><td>%2</td></tr></table>").arg(hx(s.msp), hx(s.psp));
    QString fl; for (int i = 0; i < 4; i++) fl += (s.xpsr >> (31 - i) & 1) ? "NZCV"[i] : '-';
    t += QStringLiteral("<p>旗標 %1&nbsp;&nbsp;PRIMASK %2%5<br>%3</p><p><b>呼叫堆疊</b><br>%4").arg(fl).arg(s.primask).arg(s.ipsr ? QStringLiteral("例外處理中:編號 %1").arg(s.ipsr) : "一般模式 (Thread)", where(s.r[15]), s.v7 ? QStringLiteral("&nbsp;&nbsp;BASEPRI %1&nbsp;&nbsp;FAULTMASK %2").arg(s.basepri, 2, 16, QLatin1Char('0')).arg(s.faultmask) : QString());
    int shown = 0;
    for (size_t i = s.calls.size(); i-- > 0 && shown < 15; shown++) t += "<br>" + where(s.calls[i].ret) + (s.calls[i].exc ? QStringLiteral(" ← 例外 %1").arg(s.calls[i].exc) : "");
    t += "</p>";
    if (s.fpOn) {
        t += "<p><b>FPU</b>&nbsp;&nbsp;FPSCR " + hx(s.fpscr) + "</p><table cellspacing=3>";
        for (int i = 0; i < 32; i += 2) { t += "<tr>"; for (int j = i; j < i + 2; j++) { float v; std::memcpy(&v, &s.fp[j], 4); t += QStringLiteral("<td>S%1</td><td>%2&nbsp;&nbsp;</td>").arg(j).arg(double(v), 0, 'g', 7); } t += "</tr>"; }
        t += "</table>";
    }
    if (t != lastRegs) { lastRegs = t; regs->setText(t); }
    if (s.key != diagKey || !diag->count()) {
        diagKey = s.key; diag->clear();
        for (const auto& l : s.logs) {
            auto* it = new QListWidgetItem(QStringLiteral("%1\n%2,於 %3%4").arg(QString::fromStdString(l.msg), LogicView::formatTime(double(l.ps)), where(l.pc), l.count > 1 ? QStringLiteral(",共 %1 次").arg(l.count) : ""));
            if (l.error) it->setForeground(QColor("#d03a30"));
            diag->addItem(it);
        }
        if (s.logs.empty()) diag->addItem("目前沒有問題。韌體設定有誤或使用未支援的功能時,會列在這裡。");
    }
}
void MainWindow::dragEnterEvent(QDragEnterEvent* e) { if (e->mimeData()->hasUrls()) e->acceptProposedAction(); }
void MainWindow::dropEvent(QDropEvent* e) { if (const auto u = e->mimeData()->urls(); !u.isEmpty()) openFile(u.first().toLocalFile()); }
void MainWindow::closeEvent(QCloseEvent* e) { lab.close(); QMainWindow::closeEvent(e); }
