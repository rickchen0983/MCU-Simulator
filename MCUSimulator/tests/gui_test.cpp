// 以真實滑鼠/鍵盤事件操作介面。用法:gui_test [截圖目錄]
//        gui_test 截圖目錄 F746韌體     只檢查該韌體的觸控 I2C (CH0 = PH8、CH1 = PH7)
#include "mainwindow.h"
#include "stm32big.h"
#include <QTableWidget>
#include <QTabWidget>
#include <QComboBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <QScrollArea>
#include <QSlider>
#include <QApplication>
#include <QDir>
#include <QToolButton>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QLabel>
#include <QtTest>
#include <cstdio>
#include <cstring>
static int fails = 0;
static void check(const char* n, bool ok) { std::printf("  %s %s\n", ok ? "ok  " : "FAIL", n); std::fflush(stdout); fails += !ok; }
/// 合成波形:逐步餵入與一次餵入的結果須相同
static std::vector<BusEvent> decode(BusConfig c, std::array<const TraceChannel*, 4> ch, u64 end) {
    BusDecoder once(c), steps(c); once.feed(ch, end); for (u64 t = 0; t < end; t += 777) steps.feed(ch, t); steps.feed(ch, end);
    bool same = once.out.size() == steps.out.size() && once.frames.size() == steps.frames.size();
    for (size_t i = 0; same && i < once.out.size(); i++) same = once.out[i].value == steps.out[i].value && once.out[i].start == steps.out[i].start && once.out[i].kind == steps.out[i].kind;
    if (!same) check("逐步解碼與一次解碼相同", false);
    return once.out;
}
static void busTests() {
    bool ok = true;
    for (int mode = 0; mode < 4; mode++) for (int bits : {8, 16}) for (bool lsb : {false, true}) for (bool cs : {true, false}) {
        const bool cpol = mode & 2, cpha = mode & 1; TraceChannel ck{}, mo{}, mi{}, ss{}; u64 t = 0;
        auto lv = [](bool b) { return b ? Level::High : Level::Low; };
        ck.record(Level::Low, 0); mo.record(Level::Low, 0); mi.record(Level::Z, 0); ss.record(Level::High, 0);
        ck.record(lv(cpol), t = 5000); const u32 tx[] = {0xA55A & ((1u << bits) - 1), 0x1234 & ((1u << bits) - 1), 0x0F}, rx[] = {0x3C, 0x81, 0xFF};    // 啟用 SPI 時 SCK 可能先跳到閒置電位
        t = 500000; ss.record(Level::Low, t); t += 1000;
        for (int w = 0; w < 3; w++) { if (w == 2) { t += 300000; }
            for (int i = 0; i < bits; i++) {
                const int k = lsb ? i : bits - 1 - i; auto data = [&] { mo.record(lv(tx[w] >> k & 1), t); mi.record(lv(rx[w] >> k & 1), t); };
                if (!cpha) { data(); t += 500; ck.record(lv(!cpol), t); t += 500; ck.record(lv(cpol), t); }
                else { ck.record(lv(!cpol), t); data(); t += 500; ck.record(lv(cpol), t); t += 500; }
            } }
        t += 1000; ss.record(Level::High, t);
        BusConfig c{BusConfig::Spi, mode, bits, lsb}; const auto o = decode(c, {&ck, &mo, &mi, cs ? &ss : nullptr}, t + 1);
        bool good = o.size() == 3; for (size_t i = 0; good && i < 3; i++) good = o[i].value == u32(tx[i]) && o[i].miso == rx[i] && o[i].hasMiso && o[i].bits == bits;
        if (!good) std::printf("  SPI mode %d bits %d lsb %d cs %d: %d words, first %X\n", mode, bits, lsb, cs, int(o.size()), o.empty() ? 0 : o[0].value); ok &= good;
    }
    check("SPI 四種模式、8/16 位元、MSB/LSB、有無 CS", ok);
    TraceChannel d{}, c{}; u64 t = 0; d.record(Level::High, 0); c.record(Level::High, 0);
    auto start = [&] { d.record(Level::High, t += 250); c.record(Level::High, t += 250); d.record(Level::Low, t += 250); c.record(Level::Low, t += 250); };
    auto byte = [&](int v, bool nack) { for (int i = 8; i >= 0; i--) { d.record((i ? v >> (i - 1) & 1 : nack) ? Level::High : Level::Low, t += 250); c.record(Level::High, t += 250); c.record(Level::Low, t += 500); } };
    start(); byte(0x70, false); byte(0x02, false); start(); byte(0x71, false); byte(0xAB, true); d.record(Level::Low, t += 250); c.record(Level::High, t += 250); d.record(Level::High, t += 250);
    t += 5000; start(); byte(0x3C, true); d.record(Level::Low, t += 250); c.record(Level::High, t += 250); d.record(Level::High, t += 250);
    const auto o = decode({BusConfig::I2c}, {&d, &c, nullptr, nullptr}, t + 1); using K = BusEvent;
    const std::vector<std::tuple<K::Kind, int, bool>> want{{K::Start, 0, false}, {K::Address, 0x70, false}, {K::Data, 2, false}, {K::Restart, 0, false}, {K::Address, 0x71, false}, {K::Data, 0xAB, true}, {K::Stop, 0, false}, {K::Start, 0, false}, {K::Address, 0x3C, true}, {K::Stop, 0, false}};
    ok = o.size() == want.size(); for (size_t i = 0; ok && i < o.size(); i++) ok = o[i].kind == std::get<0>(want[i]) && o[i].value == u32(std::get<1>(want[i])) && o[i].nack == std::get<2>(want[i]);
    check("I2C 起始、重複起始、位址、資料、ACK/NACK、停止", ok);
}
static void moreBusTests() {
    using K = BusEvent; auto lv = [](bool b) { return b ? Level::High : Level::Low; };
    // 一次解完與分段餵入須相同;分段的切點刻意落在訊框中間
    auto both = [](const BusConfig& c, std::array<const TraceChannel*, 4> ch, u64 end) {
        const auto one = decode(c, ch, end); BusDecoder d(c);
        for (u64 t = 0; t < end; t += std::max<u64>(1, end / 701)) { std::array<TraceChannel, 4> part; std::array<const TraceChannel*, 4> p{}; for (size_t i = 0; i < 4; i++) if (ch[i]) { part[i] = *ch[i]; std::erase_if(part[i].edges, [&](const Edge& e) { return e.ps >= t && e.ps; }); p[i] = &part[i]; } d.feed(p, t); }
        d.feed(ch, end); bool same = one.size() == d.out.size(); for (size_t i = 0; same && i < one.size(); i++) same = one[i].kind == d.out[i].kind && one[i].value == d.out[i].value && one[i].miso == d.out[i].miso;
        check("分段餵入結果相同", same); return one;
    };
    // CAN:以取樣率 24 MHz 量化
    for (double baud : {125e3, 500e3, 1e6}) {
        TraceChannel c{}; c.record(Level::High, 0); const double bit = 1e12 / baud; double t = 20 * bit;
        auto put = [&](bool b) { c.record(lv(b), u64(std::ceil(t * 24e6 / 1e12) * 1e12 / 24e6)); t += bit; };
        auto frame = [&](u32 id, bool ext, bool rtr, std::vector<int> data, bool crcBad, bool ack) {
            std::vector<bool> b{false}; auto add = [&](u32 v, int n) { while (n--) b.push_back(v >> n & 1); };
            if (ext) { add(id >> 18, 11); add(3, 2); add(id & 0x3FFFF, 18); add(rtr, 1); add(0, 2); } else { add(id, 11); add(rtr, 1); add(0, 2); }
            add(u32(data.size()), 4); if (!rtr) for (int d : data) add(u32(d), 8);
            u32 crc = 0; for (bool x : b) crc = ((crc << 1) ^ (((crc >> 14 & 1) != u32(x)) ? 0x4599u : 0u)) & 0x7FFF; add(crc ^ (crcBad ? 1 : 0), 15);
            int run = 0; bool prev = true; for (bool x : b) { put(x); run = x == prev ? run + 1 : 1; prev = x; if (run == 5) { put(!x); prev = !x; run = 1; } }
            put(true); put(!ack); for (int i = 0; i < 11; i++) put(true);
        };
        frame(0x123, false, false, {0x11, 0, 0, 0, 0xFF, 0xFF, 0xA5, 0x5A}, false, true); frame(0x1ABCDEF5, true, false, {0xDE, 0xAD}, false, true); frame(0x7FF, false, true, {0, 0, 0}, false, false); frame(0, false, false, {0x42}, true, true); t += 30 * bit;
        const auto o = both({BusConfig::Can, 0, 8, false, baud}, {&c, nullptr, nullptr, nullptr}, u64(t)); QStringList got; for (const auto& e : o) got << QString::number(int(e.kind)) + ":" + (e.kind == K::Crc ? QString(e.bad ? "bad" : "ok") : QString::number(e.value, 16)) + (e.nack ? "n" : "") + (e.miso ? "r" : "");
        const QString want = "5:123 6:8 4:11 4:0 4:0 4:0 4:ff 4:ff 4:a5 4:5a 7:ok 8:0 5:1abcdef5 6:2 4:de 4:ad 7:ok 8:0 5:7ffr 6:3 7:ok 8:0n 5:0 6:1 4:42 7:bad 8:0"; if (got.join(' ') != want) std::printf("  CAN %g: %s\n", baud, got.join(' ').toUtf8().constData());
        check("CAN 標準/擴充/遠端訊框、CRC、ACK", got.join(' ') == want); check("CAN 鮑率自動判斷", guessCanBaud(c) == baud);
    }
    for (int mode : {0, 1}) for (int bits : {16, 24, 32}) for (int slot : {bits, 32}) {
        TraceChannel ck{}, ws{}, sd{}; ck.record(Level::Low, 0); ws.record(lv(!mode), 0); sd.record(Level::Low, 0); u64 t = 100000; std::vector<u32> val; const u32 mask = bits == 32 ? ~0u : (1u << bits) - 1; std::vector<std::pair<bool, bool>> s;      // (WS, SD)
        for (u32 i = 0; i < 12; i++) { const u32 v = (0x9E3779B9u * (i + 1)) & mask; val.push_back(v); for (int k = 0; k < slot; k++) s.push_back({bool(i & 1) != bool(mode), k < bits && (v >> (bits - 1 - k) & 1)}); }
        for (size_t i = 0; i < s.size(); i++) { ck.record(Level::Low, t); ws.record(lv(mode ? s[i].first : s[std::min(i + 1, s.size() - 1)].first), t); sd.record(lv(s[i].second), t); ck.record(Level::High, t + 160000); t += 320000; }
        const auto o = both({BusConfig::I2s, mode, bits}, {&ck, &ws, &sd, nullptr}, t); bool ok = o.size() >= 10; const size_t skip = val.size() - o.size();      // 開始擷取時還不知道字的開頭,略過第一個字
        for (size_t i = 0; ok && i < o.size(); i++) ok = o[i].value == val[i + skip] && o[i].miso == ((i + skip) & 1) && o[i].bits == bits; if (!ok) std::printf("  I2S mode %d bits %d slot %d: %d words\n", mode, bits, slot, int(o.size())); check("I2S 標準 / 靠左對齊,聲道與數值", ok);
    }
    {   TraceChannel c{}; c.record(Level::High, 0); u64 t = 1'000'000'000; const u64 us = 1'000'000; auto low = [&](u64 w, u64 rest) { c.record(Level::Low, t); c.record(Level::High, t += w * us); t += rest * us; };
        auto reset = [&](bool dev) { low(480, 30); if (dev) low(120, 300); else t += 450 * us; }; auto byte = [&](int v) { for (int i = 0; i < 8; i++) v >> i & 1 ? low(6, 64) : low(60, 10); };
        reset(true); byte(0xCC); byte(0x44); reset(true); byte(0xCC); byte(0xBE); byte(0x50); byte(0x05); reset(false); t += 1000 * us;
        const auto o = both({BusConfig::OneWire}, {&c, nullptr, nullptr, nullptr}, t); QStringList g; for (const auto& e : o) g << QString::number(int(e.kind)) + ":" + QString::number(e.value, 16) + (e.nack ? "n" : "");
        if (g.join(' ') != "9:0 10:cc 4:44 9:0 10:cc 4:be 4:50 4:5 9:0n") std::printf("  1-Wire: %s\n", g.join(' ').toUtf8().constData()); check("1-Wire 重置、回應、命令與資料", g.join(' ') == "9:0 10:cc 4:44 9:0 10:cc 4:be 4:50 4:5 9:0n"); }
    // 觸發:取樣分塊大小不影響結果
    for (size_t chunk : {size_t(1), size_t(997), size_t(65536)}) {
        std::vector<u8> s(5'000'000, 0xFF); for (size_t i = 0; i < s.size(); i++) { if (i / 500 & 1) s[i] &= 0xFD; if (i >= 4'200'000) s[i] &= 0xFE; }      // CH2 = 1 kHz;CH1 於 4.2 s 下降
        RealLa la; la.begin(1000000, {0, RealLa::Trigger::Fall, 0.01, 0.02}); for (size_t o = 0; o < s.size(); o += chunk) la.ingest(&s[o], std::min(chunk, s.size() - o));
        const Measure m = measure(la.ch[1]); const bool ok = !la.armed && la.triggerPs == 1e10 && la.nowPs() == 30'000'000'000ull && la.ch[0].edges.size() == 2 && la.ch[0].edges[1].ps == 10'000'000'000ull && std::abs(m.freq - 1000) < 1e-6 && std::abs(m.duty - .5) < 1e-9 && std::abs(m.minHigh - 5e-4) < 1e-12 && std::abs(m.maxLow - 5e-4) < 1e-12;
        if (!ok) std::printf("  觸發 %g 總長 %g CH1 %d CH2 %g Hz\n", la.triggerPs, double(la.nowPs()), int(la.ch[0].edges.size()), m.freq); check("觸發前 10 ms、後 20 ms,頻率 / duty / 脈寬", ok);
        RealLa no; no.begin(1000000, {0, RealLa::Trigger::Rise, 0.01, 0.02}); if (chunk > 1) { for (size_t o = 0; o < s.size(); o += chunk) no.ingest(&s[o], std::min(chunk, s.size() - o)); check("方向不符不觸發,等待時記錄不累積", no.armed && no.ch[1].edges.size() < 2200); }
    }
}
/// 韌體設定的腳位用途,以「腳位=文字」逐一比對;未設定寫成空字串
static void checkPinUses(MainWindow& w, const char* name, const std::vector<std::pair<const char*, QString>>& want) {
    bool ok = true;
    for (const auto& [pinName, text] : want) {
        int port = 0, pin = 0;
        Machine::parsePin(pinName, port, pin);
        const PinUse use = w.sim.with([&](Machine& m) { return pinUse(m, {port, pin}); });
        if (use.text == text && (use.kind == PinKind::Unset) == text.isEmpty()) continue;
        std::printf("  %s 是「%s」,應為「%s」\n", pinName, use.text.toUtf8().constData(), text.toUtf8().constData());
        ok = false;
    }
    check(name, ok);
}
int main(int argc, char** argv) {
    qputenv("MCUSIM_PIPE", "mcusim-gui-test-" + QByteArray::number(QCoreApplication::applicationPid()));      // 不與使用中的 Keil 互相干擾
    busTests(); moreBusTests();
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion"); QApplication::setFont(QFont("Microsoft JhengHei UI", 9));
    const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : ".";
    MainWindow w; w.show(); w.loadDemo();
    if (!QTest::qWaitForWindowExposed(&w)) return 2;
    // 快速鍵只送到使用中的視窗:焦點被其他視窗搶走時先取回
    auto key = [&](Qt::Key k, Qt::KeyboardModifiers m = {}) { for (int i = 0; i < 20 && !w.isActiveWindow(); i++) { if (!i) std::printf("  (主視窗沒有焦點,重新啟用)\n"); w.raise(); w.activateWindow(); (void)QTest::qWaitForWindowActive(&w, 250); } QTest::keyClick(&w, k, m); };
    auto shot = [&](const char* n) { w.grab().save(dir + "/" + n); };
    auto period = [&] { return w.sim.with([&](Machine& m) { u32 v = 0; m.peek(w.sim.image.find("period")->addr, 4, v); return v; }); };

    if (argc > 2 && !strcmp(argv[2], "--la")) {                          // 需要接上實體 LA
        LaWindow& l = w.lab; l.show();
        auto shotLa = [&](const char* n) { l.grab().save(dir + "/" + n); };
        for (int i : {5, 3, 0}) {                                       // 24、8、1 MHz:重複開始與停止
            l.rate->setCurrentIndex(i); l.run->click(); const bool up = QTest::qWaitFor([&] { return l.logic->now() > 0; }, 15000);
            QElapsedTimer t; t.start(); const double a = l.logic->now(); QTest::qWait(4000); const double x = (l.logic->now() - a) / 1e9 / double(t.elapsed()); const bool on = l.la.capturing();
            std::printf("  %s:實際時間的 %.3f 倍  %s\n", l.rate->currentText().toUtf8().constData(), x, l.notice->text().toUtf8().constData()); check("連續擷取", up && on && x > 0.97 && x < 1.03);
            if (i == 3) shotLa("gui-la.png");
            l.run->click(); check("停止", !l.la.capturing());
        }
        for (int c = 0; c < 8; c++) std::printf("  CH%d 邊緣 %d\n", c + 1, int(l.la.ch[size_t(c)].edges.size()) - 1);
        l.trigCh->setCurrentIndex(1); emit l.trigCh->activated(1); l.run->click(); QTest::qWait(3000); std::printf("  %s\n", l.state->text().toUtf8().constData()); check("沒有訊號時等待觸發", l.la.capturing() && l.state->text() == "等待觸發…"); l.run->click(); check("等待中可停止", !l.la.capturing()); l.trigCh->setCurrentIndex(0);
        l.run->click(); (void)QTest::qWaitFor([&] { return l.logic->now() > 0; }, 15000); l.close(); check("關閉視窗即停止擷取", !l.la.capturing() && l.logic->now() > 0);
        return fails != 0;
    }
    if (argc > 2) {
        for (int c = 0; c < Simulator::Channels; c++) w.sim.disconnectProbe(c);
        check("載入韌體", w.openFile(QString::fromLocal8Bit(argv[2]))); w.sim.connectProbe(0, {7, 8}); w.sim.connectProbe(1, {7, 7}); w.sim.start(); QTest::qWait(2500);
        w.wave->proto->setCurrentIndex(1); emit w.wave->proto->activated(1); QTest::qWait(1000); w.sim.pause(); QTest::qWait(300);
        const int n = w.framesPanel->frames->topLevelItemCount(); std::printf("  %s / %s,%d 筆\n", w.wave->busCh[0]->currentText().toUtf8().constData(), w.wave->busCh[1]->currentText().toUtf8().constData(), n);
        for (int i = std::max(0, n - 4); i < n; i++) std::printf("  %s\n", w.framesPanel->frames->topLevelItem(i)->text(1).toUtf8().constData());
        if (n > 1) { w.logic->zoomTo(w.framesPanel->frames->topLevelItem(n - 2)->data(0, Qt::UserRole).toDouble() - 3e7, w.framesPanel->frames->topLevelItem(n - 1)->data(0, Qt::UserRole + 1).toDouble() + 3e7); QTest::qWait(60); }
        shot("gui-firmware.png"); check("有 I2C 資料", n > 1); return fails != 0;
    }
    auto wires = [&] { int n = 0; for (const auto& p : w.sim.probes) n += p.pin.has_value(); return n; };
    auto wire = [&](std::initializer_list<PinId> pins) { int c = 0; for (const PinId& p : pins) w.sim.connectProbe(c++, p); };
    check("開啟時 LA 沒有接線", w.sim.loaded() && wires() == 0); shot("gui-start.png"); wire({{0, 5}, {0, 6}, {0, 2}});
    check("接上 PA5/PA6/PA2", w.sim.channelOf({0, 5}) == 0 && w.sim.channelOf({0, 6}) == 1 && w.sim.channelOf({0, 2}) == 2);
    QTest::mouseClick(w.board, Qt::LeftButton, {}, w.board->pinPoint({2, 13}));
    check("點腳位接到下一個空通道", w.sim.channelOf({2, 13}) == 3);
    QTest::mousePress(w.board, Qt::LeftButton, {}, w.board->channelPoint(6)); QTest::mouseMove(w.board, w.board->pinPoint({0, 3})); QTest::qWait(30); shot("gui-drag.png");
    QTest::mouseRelease(w.board, Qt::LeftButton, {}, w.board->pinPoint({0, 3}));
    check("從通道拖曳接到 PA3", w.sim.channelOf({0, 3}) == 6);

    key(Qt::Key_F5);
    QTest::qWait(300);
    const u64 a = w.sim.with([](Machine& m) { return m.nowPs(); }); QElapsedTimer t; t.start(); QTest::qWait(1500);
    const double ratio = double(w.sim.with([](Machine& m) { return m.nowPs(); }) - a) / 1e9 / double(t.elapsed());
    std::printf("  即時倍率 %.3f\n", ratio); check("48 MHz 即時執行", ratio > 0.97 && ratio < 1.03);
    QTest::keyClicks(w.serialIn, "t"); QTest::keyClick(w.serialIn, Qt::Key_Return);
    check("序列埠指令有回應", QTest::qWaitFor([&] { return w.serial->toPlainText().contains("uptime"); }, 2000));
    QTest::mousePress(w.board, Qt::LeftButton, {}, w.board->buttonPoint()); QTest::qWait(150); QTest::mouseRelease(w.board, Qt::LeftButton, {}, w.board->buttonPoint());
    check("按下 B1 觸發 EXTI", period() == 100);
    QTest::qWait(700); shot("gui-running.png");
    checkPinUses(w, "F030 腳位用途", {{"PA5", "輸出"}, {"PA2", "USART2 TX"}, {"PA3", "USART2 RX"}, {"PA6", "TIM3 CH1"}, {"PA13", "除錯"}, {"PC13", "輸入"}, {"PB12", ""}});
    key(Qt::Key_F5); check("暫停", !w.sim.isRunning());

    QByteArray tx; for (const auto& b : w.logic->decoded(2)) tx.append(char(b.value));
    check("波形解碼與序列埠文字一致", QString::fromLatin1(tx).remove('\r') == w.serial->toPlainText());
    check("PA3 解碼出送入的 t", w.logic->decoded(6).size() == 1 && w.logic->decoded(6)[0].value == 't');
    if (w.logic->decoded(6).empty()) return 1;
    const double rx = double(w.logic->decoded(6)[0].start);
    w.logic->zoomTo(rx - 1e8, rx + 9e8); QTest::qWait(50);
    QString info; QObject::connect(w.logic, &LogicView::info, [&](const QString& s) { info = s; });
    const int y = w.logic->height() / 2;
    QTest::mouseClick(w.logic, Qt::LeftButton, {}, {400, y}); QTest::mouseClick(w.logic, Qt::LeftButton, Qt::ShiftModifier, {700, y});
    check("兩個游標量測時間差", info.contains("A–B")); shot("gui-zoom.png");
    w.logic->fit(); QTest::qWait(50); shot("gui-fit.png");
    w.sim.disconnectProbe(3); check("拔除探針", w.sim.channelOf({2, 13}) == -1 && w.sim.with([](Machine& m) { return m.trace.size(); }) == 4);

    key(Qt::Key_F5); QTest::keyClicks(w.serialIn, "x"); QTest::keyClick(w.serialIn, Qt::Key_Return);
    check("HardFault 自動暫停並指出位置", QTest::qWaitFor([&] { return w.notice->text().contains("command+"); }, 2000) && !w.sim.isRunning()); shot("gui-fault.png");
    key(Qt::Key_F10); key(Qt::Key_R, Qt::ControlModifier | Qt::ShiftModifier);
    check("重置後時間歸零", w.sim.with([](Machine& m) { return m.cycles; }) == 0);
    check("拒絕不存在的檔案並顯示原因", !w.openFile("nope.elf") && w.notice->isVisible());

    auto pick = [&](const char* id) {                                   // 與使用者從選單選板相同的路徑
        w.boards->setCurrentIndex(w.boards->findData(id)); emit w.boards->activated(w.boards->currentIndex());
        w.loadDemo();
    };
    auto protocol = [&](int i) { w.wave->proto->setCurrentIndex(i); emit w.wave->proto->activated(i); QTest::qWait(300); };
    auto frameRows = [&] { QStringList l; for (int i = 0; i < w.framesPanel->frames->topLevelItemCount(); i++) l << w.framesPanel->frames->topLevelItem(i)->text(1); return l; };
    auto level = [&](const char* n) { int p, b; Machine::parsePin(n, p, b); return w.sim.with([&](Machine& m) { return m.pinLevel(p, b); }); };
    auto speed = [&] { const u64 b = w.sim.with([](Machine& m) { return m.nowPs(); }); QElapsedTimer e; e.start(); QTest::qWait(1000); return double(w.sim.with([](Machine& m) { return m.nowPs(); }) - b) / 1e9 / double(e.elapsed()); };
    auto errors = [&] { return w.sim.with([](Machine& m) { int n = 0; for (const auto& [k, l] : m.logs) { std::printf("  診斷:%s\n", l.msg.c_str()); n++; } return n; }); };

    std::printf("L476G-DISCO\n");
    pick("l476g-disco"); check("換板並載入示範,新板沒有接線", w.sim.board() == "l476g-disco" && w.sim.loaded() && wires() == 0);
    wire({{1, 2}, {4, 8}, {3, 5}, {3, 1}, {3, 4}, {3, 3}});
    pick("nucleo-f030"); check("換回 F030:恢復它的接線", wires() == 4 && w.sim.channelOf({0, 5}) == 0 && w.sim.channelOf({0, 6}) == 1 && w.sim.channelOf({0, 2}) == 2 && w.sim.channelOf({0, 3}) == 6);
    w.sim.start(); QTest::qWait(300); w.sim.pause(); check("恢復的接線有波形", w.sim.with([](Machine& m) { return m.channel(0, 2)->edges.size(); }) > 10);
    pick("l476g-disco"); check("換回 L476:恢復它的接線", wires() == 6 && w.sim.channelOf({1, 2}) == 0 && w.sim.channelOf({3, 3}) == 5);
    key(Qt::Key_F5); QTest::qWait(1200);
    double v = speed(); std::printf("  即時倍率 %.3f\n", v); check("80 MHz 即時執行", v > 0.95 && v < 1.05);
    check("玻璃 LCD 有內容", w.sim.with([](Machine& m) { auto& x = dynamic_cast<Stm32l476&>(m); int n = 0; for (int i = 0; i < 6; i++) n += x.lcd->digit(i) != 0; return x.lcd->on() && n > 2; }));
    const char* joy[] = {"PA0", "PA1", "PA2", "PA3", "PA5"}; bool ok = true;
    for (int i = 0; i < 5; i++) {
        QTest::mousePress(w.board, Qt::LeftButton, {}, w.board->buttonPoint(i)); const bool on = level(joy[i]) == Level::High; QTest::qWait(80);
        if (i == 3) shot("gui-l476.png");
        QTest::mouseRelease(w.board, Qt::LeftButton, {}, w.board->buttonPoint(i)); ok &= on && level(joy[i]) != Level::High; QTest::qWait(80);
    }
    check("搖桿五個方向", ok);
    check("板上訊號可接探針", w.sim.channelOf({3, 5}) >= 0 && w.sim.with([](Machine& m) { return m.channel(3, 5)->edges.size(); }) > 10);
    QTest::keyClicks(w.serialIn, "HELLO"); w.serialIn->setFocus(); QTest::keyClick(w.serialIn, Qt::Key_Return); QTest::qWait(1500); shot("gui-l476-text.png");
    checkPinUses(w, "L476 腳位用途", {{"PB2", "輸出"}, {"PE8", "TIM1 CH1N"}, {"PD5", "USART2 TX"}, {"PD1", "SPI2 SCK"}, {"PD4", "SPI2 MOSI"}, {"PA0", "輸入"}, {"PE15", ""}});
    check("無診斷訊息", errors() == 0);
    key(Qt::Key_F5);
    { QByteArray t2; const int c = w.sim.channelOf({3, 5}); w.logic->fit(); QTest::qWait(50); for (const auto& b : w.logic->decoded(c)) t2.append(char(b.value)); check("PD5 波形解碼與序列埠文字一致", !t2.isEmpty() && QString::fromUtf8(t2).remove('\r') == w.serial->toPlainText()); }

    w.sim.connectProbe(6, {3, 7}); key(Qt::Key_F5); protocol(2);        // PD7 = 陀螺儀 CS;執行中途才選協定
    { const int sck = w.wave->busCh[0]->currentData().toInt(), cs = w.wave->busCh[3]->currentData().toInt(); std::printf("  SPI 通道 SCK %d CS %d 模式 %d 位元 %d\n", sck, cs, w.wave->spiMode->currentIndex(), w.wave->spiBits->value());
      check("SPI 自動找到通道", sck == w.sim.channelOf({3, 1}) && w.wave->busCh[1]->currentData().toInt() == w.sim.channelOf({3, 4}) && w.wave->busCh[2]->currentData().toInt() == w.sim.channelOf({3, 3}) && cs == 6); }
    check("SPI 清單持續更新", QTest::qWaitFor([&] { return w.framesPanel->frames->topLevelItemCount() > 3; }, 3000)); key(Qt::Key_F5); QTest::qWait(250);
    { const QStringList l = frameRows(); std::printf("  %s\n", l.last().toUtf8().constData()); emit w.framesPanel->frames->itemClicked(w.framesPanel->frames->topLevelItem(w.framesPanel->frames->topLevelItemCount() - 1), 0); QTest::qWait(60); shot("gui-spi.png");
      check("所有波形列都看得到", w.logic->height() >= w.logic->minimumSizeHint().height());
      bool good = true; for (const auto& s : l) good &= s.contains("MOSI ") && s.contains("MISO ") && !s.contains('?'); check("SPI 每筆都有 MOSI 與 MISO,沒有殘缺", good); }
    protocol(0); check("關閉協定解析", !w.wave->busCh[0]->isVisible() && w.framesPanel->frames->topLevelItemCount() == 0);

    std::printf("F746G-DISCO\n");
    pick("f746g-disco"); check("換板並載入示範", w.sim.board() == "f746g-disco" && w.sim.loaded() && wires() == 0);
    wire({{8, 1}, {1, 4}, {0, 9}, {7, 7}, {7, 8}});
    check("載入後提示已載入的韌體", w.notice->isVisible() && w.notice->text().contains("已載入 demo_f746.elf")); shot("gui-loaded.png");
    key(Qt::Key_F5); QTest::qWait(1500);
    v = speed(); std::printf("  即時倍率 %.3f\n", v);
    auto pixels = [&] { return w.sim.with([](Machine& m) { std::vector<u32> px; int a, b; dynamic_cast<Stm32f746&>(m).screen(px, a, b); return px; }); };
    const auto before = pixels();
    QTest::mousePress(w.board, Qt::LeftButton, {}, w.board->screenPoint(120, 120));
    for (int i = 0; i <= 20; i++) { QTest::mouseMove(w.board, w.board->screenPoint(120 + i * 10, 120 + int(50 * std::sin(i * .5)))); QTest::qWait(40); }
    QTest::mouseRelease(w.board, Qt::LeftButton, {}, w.board->screenPoint(320, 120)); QTest::qWait(200);
    auto diff = [&](const std::vector<u32>& a, const std::vector<u32>& b) { int n = 0; for (int y = 60; y < 190; y++) for (int x = 100; x < 340; x++) n += a[size_t(y * 480 + x)] != b[size_t(y * 480 + x)]; return n; };
    const auto drawn = pixels(); std::printf("  畫出 %d 點\n", diff(before, drawn)); check("滑鼠在螢幕上畫線", diff(before, drawn) > 500); shot("gui-f746.png");
    checkPinUses(w, "F746 腳位用途", {{"PI1", "輸出"}, {"PB4", "TIM3 CH1"}, {"PA9", "USART1 TX"}, {"PH7", "I2C3 SCL"}, {"PH8", "I2C3 SDA"}, {"PI11", "輸入"}, {"PK3", "輸出"}, {"PG7", ""}});
    auto* sl = w.analog->findChild<QSlider*>("PA0"); if (!sl) sl = w.analog->findChild<QSlider*>(); check("A0 類比滑桿", sl != nullptr); if (sl) sl->setValue(200); QTest::qWait(300);
    QTest::mousePress(w.board, Qt::LeftButton, {}, w.board->buttonPoint(0)); QTest::qWait(150); QTest::mouseRelease(w.board, Qt::LeftButton, {}, w.board->buttonPoint(0)); QTest::qWait(500);
    check("按下 B1 清除畫面", diff(before, pixels()) < 200); shot("gui-f746-clear.png");
    check("無診斷訊息", errors() == 0);
    {   // SD 卡:選資料夾、存成映像檔、插入映像檔、退卡
        auto inserted = [&] { return w.sim.with([](Machine& m) { return m.pinLevel(2, 13) == Level::Low; }); }; auto* b = w.findChild<QToolButton*>("sdButton");
        QDir().mkpath(dir + "/sd/資料"); QFile f(dir + "/sd/資料/讀我.txt"); (void)f.open(QIODevice::WriteOnly); f.write("hello"); f.close();
        check("未插卡", b && b->isVisible() && !inserted());
        check("插入資料夾", w.insertCard(dir + "/sd") && inserted() && b->text() == "SD 卡:sd"); shot("gui-sd.png");
        w.sim.saveCard((dir + "/sd.img").toStdWString()); check("插入映像檔", w.insertCard(dir + "/sd.img") && inserted() && b->text() == "SD 卡:sd.img");
        check("來源不存在:保留原來的卡", !w.insertCard(dir + "/none.img") && inserted() && w.notice->isVisible());
        check("退卡", w.insertCard({}) && !inserted() && b->text() == "SD 卡"); QDir(dir + "/sd").removeRecursively(); QFile::remove(dir + "/sd.img");
    }
    key(Qt::Key_F5);
    protocol(1);
    { const QStringList l = frameRows(); std::printf("  %d 筆:%s\n", int(l.size()), l.mid(0, 4).join(" | ").toUtf8().constData());
      check("I2C 自動找到 SDA = PH8、SCL = PH7", w.wave->busCh[0]->currentData().toInt() == w.sim.channelOf({7, 8}) && w.wave->busCh[1]->currentData().toInt() == w.sim.channelOf({7, 7}));
      check("I2C 讀出觸控晶片 ID", l.size() > 3 && l[0].startsWith("寫 0x38: A8") && l[1].startsWith("讀 0x38: 51"));
      emit w.framesPanel->frames->itemClicked(w.framesPanel->frames->topLevelItem(0), 0); QTest::qWait(60); shot("gui-i2c.png"); }
    {   // 實體 LA:以合成取樣代替裝置,CH1 = SDA、CH2 = SCL,4 MHz
        std::vector<u8> s(4000, 0xFF); auto put = [&](bool d, bool c) { s.insert(s.end(), 10, u8(0xFC | (c ? 2 : 0) | (d ? 1 : 0))); };
        auto start = [&] { put(1, 1); put(0, 1); put(0, 0); }; auto byte = [&](int v, bool nack) { for (int i = 8; i >= 0; i--) { const bool b = i ? v >> (i - 1) & 1 : nack; put(b, 0); put(b, 1); put(b, 1); put(b, 0); } };
        for (int k = 0; k < 50; k++) { start(); byte(0x70, false); byte(0x02, false); put(1, 0); start(); byte(0x71, false); byte(0x5A, true); put(0, 0); put(0, 1); put(1, 1); s.insert(s.end(), 3000, 0xFF); }
        LaWindow& l = w.lab; for (QAction* x : w.findChildren<QAction*>()) if (x->text() == "實體 LA…") x->trigger();
        QTest::qWait(100); check("實體 LA 開在獨立視窗,主視窗不變", l.isVisible() && l.isWindow() && !w.logic->real() && frameRows().size() > 3);
        const int rows0 = w.framesPanel->frames->topLevelItemCount(); l.la.begin(4000000);
        for (size_t o = 0; o < s.size(); o += 997) l.la.ingest(&s[o], std::min<size_t>(997, s.size() - o));
        l.wave->proto->setCurrentIndex(1); emit l.wave->proto->activated(1); QTest::qWait(300);
        auto* f = l.framesPanel->frames; std::printf("  LA %d 筆:%s\n", f->topLevelItemCount(), f->topLevelItem(0)->text(1).toUtf8().constData());
        check("實體 LA:自動分辨 SDA / SCL 並解析", f->isVisible() && f->topLevelItemCount() == 100 && f->topLevelItem(0)->text(1) == "寫 0x38: 02" && f->topLevelItem(1)->text(1) == "讀 0x38: 5A" && l.wave->busCh[0]->currentData().toInt() == 0 && l.wave->busCh[1]->currentData().toInt() == 1);
        check("實體 LA:時間依取樣率換算", std::abs(l.logic->now() - double(s.size()) * 250000) < 1);
        for (int i = 2; i < 8; i++) l.show8[i]->click(); emit f->itemClicked(f->topLevelItem(0), 0); QTest::qWait(60); l.grab().save(dir + "/gui-la-i2c.png");
        // 搜尋、量測、儲存與開啟
        l.framesPanel->search->setText("讀 0x38"); check("搜尋解析結果", l.framesPanel->find(1) && l.framesPanel->found->text() == "第 2 / 100 筆" && l.framesPanel->find(1) && l.framesPanel->found->text() == "第 4 / 100 筆" && l.framesPanel->find(-1) && l.framesPanel->found->text() == "第 2 / 100 筆"); l.framesPanel->search->setText("99 99"); check("搜尋不到時提示", !l.framesPanel->find(1) && l.framesPanel->found->text() == "找不到");
        l.tabs->setCurrentIndex(0); QTest::qWait(800); std::printf("  CH2 %s %s %s\n", l.table->item(1, 0)->text().toUtf8().constData(), l.table->item(1, 2)->text().toUtf8().constData(), l.table->item(1, 3)->text().toUtf8().constData()); check("量測表", l.table->rowCount() == 2 && l.table->item(1, 0)->text().endsWith("kHz")); l.grab().save(dir + "/gui-la-measure.png");
        { const QString path = dir + "/test.mcula"; const auto keep = l.la.ch; const double end = l.logic->now(); check("儲存", l.saveFile(path)); l.la.clear(); QTest::qWait(300); check("清除後沒有資料", l.logic->now() == 0); check("重新開啟", l.openFile(path) && l.logic->now() == end && f->topLevelItemCount() == 100);
          bool same = true; for (size_t i = 0; i < 8; i++) { same &= keep[i].edges.size() == l.la.ch[i].edges.size(); for (size_t k = 0; same && k < keep[i].edges.size(); k++) same &= keep[i].edges[k].ps == l.la.ch[i].edges[k].ps && keep[i].edges[k].level == l.la.ch[i].edges[k].level; } check("重新開啟後波形完全相同", same);
          QFile q(path); (void)q.open(QIODevice::ReadWrite); q.resize(q.size() - 9); q.close(); check("損毀的檔案:拒絕並保留目前波形", !l.openFile(path) && l.logic->now() == end && l.notice->isVisible()); QFile::remove(path); }
        for (int i = 3; i < 6; i++) { l.wave->proto->setCurrentIndex(i); emit l.wave->proto->activated(i); QTest::qWait(60); } l.wave->proto->setCurrentIndex(1); emit l.wave->proto->activated(1); QTest::qWait(60);
        std::printf("  %s | %s\n", l.device->text().toUtf8().constData(), l.ports->text().toUtf8().constData()); check("顯示 LA 與 COM port 狀態", l.device->text().startsWith("LA:") && l.ports->text().startsWith("COM port:"));
        l.la.clear(); QTest::qWait(300); check("實體 LA:清除記錄,不影響模擬波形", f->topLevelItemCount() == 0 && w.framesPanel->frames->topLevelItemCount() == rows0);
        l.close(); check("關閉實體 LA 視窗", !l.isVisible() && w.isVisible());
        const bool own = w.isActiveWindow(); w.activateWindow(); const bool active = QTest::qWaitForWindowActive(&w, 2000); std::printf("  主視窗焦點:關閉後 %d,啟用後 %d\n", own, active);
    }
    std::swap(w.sim.probes[3], w.sim.probes[4]); emit w.sim.probesChanged(); QTest::qWait(50); check("SDA / SCL 接反時不會當掉", true); std::swap(w.sim.probes[3], w.sim.probes[4]); emit w.sim.probesChanged();
    key(Qt::Key_F5); QTest::qWait(400); w.wave->hold->click(); QTest::qWait(300);
    { auto state = [&] { return std::pair{w.framesPanel->frames->topLevelItemCount(), w.framesPanel->frames->topLevelItem(w.framesPanel->frames->topLevelItemCount() - 1)->text(0)}; };
      auto time = [&] { return w.sim.with([](Machine& m) { return m.nowPs(); }); }; auto picture = [&] { return w.logic->grab().toImage(); };
      const auto s0 = state(); const u64 t0 = time(); const QImage p0 = picture(); QTest::qWait(700); const QImage p1 = picture();
      check("暫停顯示:清單與波形不動,韌體繼續執行", state() == s0 && p0 == p1 && time() > t0 + 500'000'000'000 && w.sim.isRunning()); shot("gui-hold.png");
      protocol(1); check("暫停中重新解析,只含暫停前的資料", state() == s0);
      w.wave->hold->click(); QTest::qWait(400); check("繼續顯示:補上暫停期間的資料並跟隨最新", state().second != s0.second && w.logic->follow && state().first >= s0.first);
      w.wave->hold->click(); w.sim.reset(); QTest::qWait(400); check("重置後自動解除暫停", !w.logic->frozen() && !w.wave->hold->isChecked()); QTest::qWait(300); key(Qt::Key_F5); QTest::qWait(250); }
    w.wave->busCh[1]->setCurrentIndex(0); emit w.wave->busCh[1]->activated(0); QTest::qWait(50); check("未指定 SCL 時沒有結果", w.framesPanel->frames->topLevelItemCount() == 0); shot("gui-i2c-missing.png");
    w.sim.halt(); w.sim.with([](Machine& m) { m.clearTrace(); }); protocol(1); check("清除記錄後清單也清空", w.framesPanel->frames->topLevelItemCount() == 0);
    const QString other = QStringLiteral(SRC_DIR "/../build/demo.elf");
    check("手動選板後載入其他板的韌體:不換板,只提醒", w.openFile(other) && w.sim.board() == "f746g-disco" && w.notice->text().contains("F030") && w.boards->currentData() == "f746g-disco");
    w.chosen = false;
    check("未選板時自動換板", w.openFile(other) && w.sim.board() == "nucleo-f030" && w.notice->text().contains("F030"));
    std::printf(fails ? "失敗 %d 項\n" : "介面測試通過\n", fails);
    return fails != 0;
}
