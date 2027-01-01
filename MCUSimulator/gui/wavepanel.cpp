#include "wavepanel.h"
#include "framespanel.h"
#include "ui_wavepanel.h"

#include <QFileDialog>
#include <QFontDatabase>
#include <filesystem>
#include <fstream>

// 與 wavepanel.ui 下拉選單的項目順序相同;「協定解析」的順序同 BusConfig::Proto
static constexpr std::array<int, 3> I2sBitChoices{16, 24, 32};
static constexpr std::array<double, 11> CanRates{10e3, 20e3, 33333, 50e3, 83333, 100e3, 125e3, 250e3, 500e3, 800e3, 1e6};

WavePanel::WavePanel(QWidget* parent) : QWidget(parent), ui(std::make_unique<Ui::WavePanel>()) {
    ui->setupUi(this);
    logic = ui->logic;
    hold = ui->hold;
    proto = ui->proto;
    busCh = {ui->busCh0, ui->busCh1, ui->busCh2, ui->busCh3};
    busLabel = {ui->busLabel0, ui->busLabel1, ui->busLabel2, ui->busLabel3};
    spiMode = ui->spiMode;
    spiBits = ui->spiBits;
    spiOrder = ui->spiOrder;
    i2sMode = ui->i2sMode;
    i2sBits = ui->i2sBits;
    canRate = ui->canRate;

    ui->info->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    ui->busBar->hide();
    connectToolbar();
    connectProtocolSettings();
}

WavePanel::~WavePanel() = default;

void WavePanel::setup(Simulator& sim, FramesPanel* panel) {
    framesPanel = panel;
    framesPanel->setLogicView(logic);
    logic->setSource(sim);
    hold->setToolTip("凍結波形與協定解析清單,韌體繼續執行、記錄也不中斷;再按一次回到最新");
    proto->setToolTip("把波形解析成資料(UART 會自動解析)");
    ui->autoButton->setToolTip("依韌體目前的腳位設定重新指定通道");
}

void WavePanel::setup(RealLa& la, FramesPanel* panel) {
    framesPanel = panel;
    framesPanel->setLogicView(logic);
    logic->setSource(la);
    hold->setToolTip("凍結波形與協定解析清單,擷取不中斷;再按一次回到最新");
    proto->setToolTip("把波形解析成資料;UART 請在通道上按右鍵設定");
    ui->autoButton->setToolTip("依目前的波形找出時脈並重新指定通道");
}

void WavePanel::connectToolbar() {
    connect(ui->followButton, &QPushButton::toggled, this, [this](bool on) {
        if (on) hold->setChecked(false);
        logic->follow = on;
        logic->update();
    });
    connect(logic, &LogicView::followChanged, ui->followButton, &QPushButton::setChecked);
    connect(hold, &QPushButton::toggled, this, [this](bool on) {
        hold->setText(on ? "繼續顯示" : "暫停顯示");
        logic->freeze(on);
        framesPanel->refresh();
    });
    connect(ui->fitButton, &QPushButton::clicked, logic, &LogicView::fit);
    connect(ui->clearButton, &QPushButton::clicked, this, [this] {
        hold->setChecked(false);
        logic->clearRecord();
        logic->clearCursors();
    });
    connect(ui->exportButton, &QPushButton::clicked, this, &WavePanel::exportTrace);
    connect(logic, &LogicView::info, ui->info, &QLabel::setText);
}

void WavePanel::connectProtocolSettings() {
    connect(proto, &QComboBox::activated, this, &WavePanel::chooseProtocol);
    connect(ui->autoButton, &QPushButton::clicked, this, &WavePanel::chooseProtocol);

    for (QComboBox* box : busCh) connect(box, &QComboBox::activated, this, &WavePanel::applyBus);
    for (QComboBox* box : {spiMode, spiOrder, i2sMode, i2sBits, canRate}) {
        connect(box, &QComboBox::activated, this, &WavePanel::applyBus);
    }
    connect(spiBits, &QSpinBox::valueChanged, this, &WavePanel::applyBus);
}

void WavePanel::channelsChanged() {
    fillBusChannels();
    applyBus();
}

void WavePanel::restart() {
    hold->setChecked(false);
    logic->clearCursors();
    emit logic->followChanged(true);
}

void WavePanel::tick() {
    // 重置、換韌體或重新擷取後時間歸零,暫停的位置已不存在
    if (logic->frozen() && logic->now() < logic->frozenPs) hold->setChecked(false);
    if (proto->currentIndex()) framesPanel->refresh();
}

// ---------------------------------------------------------------- 協定設定

/// 更新各訊號可選擇的通道,保留原本的選擇
void WavePanel::fillBusChannels() {
    for (QComboBox* box : busCh) {
        const QVariant old = box->currentData();
        box->clear();
        box->addItem("未接", -1);
        for (int ch = 0; ch < Simulator::Channels; ch++) {
            const auto& pin = logic->probes()[size_t(ch)].pin;
            if (!pin) continue;
            box->addItem(logic->real() ? pin->name() : QStringLiteral("CH%1 %2").arg(ch).arg(pin->name()), ch);
        }
        box->setCurrentIndex(std::max(0, old.isValid() ? box->findData(old) : 0));
    }
}

/// 選擇協定或按「自動判斷」:只顯示這個協定需要的設定,並自動找出通道
void WavePanel::chooseProtocol() {
    BusConfig c = config();
    const bool on = c.proto != BusConfig::None;
    const QStringList names = LogicView::lineNames(c.proto);
    for (int i = 0; i < 4; i++) {
        busLabel[size_t(i)]->setText(names.value(i));
        busLabel[size_t(i)]->setVisible(i < names.size());
        busCh[size_t(i)]->setVisible(i < names.size());
    }
    ui->spiOnly->setVisible(c.proto == BusConfig::Spi);
    ui->i2sOnly->setVisible(c.proto == BusConfig::I2s);
    ui->canOnly->setVisible(c.proto == BusConfig::Can);
    ui->busBar->setVisible(on);
    fillBusChannels();

    if (on) {
        std::array<int, 4> lines;
        logic->guessBus(c, lines);
        for (size_t i = 0; i < 4; i++) busCh[i]->setCurrentIndex(std::max(0, busCh[i]->findData(lines[i])));

        if (c.proto == BusConfig::Can) {
            const auto rate = std::find(CanRates.begin(), CanRates.end(), c.baud);
            canRate->setCurrentIndex(rate == CanRates.end() ? 0 : int(rate - CanRates.begin()));
        }
        if (c.proto == BusConfig::Spi) {
            const QSignalBlocker blocker(spiBits);    // 最後才一起套用
            spiMode->setCurrentIndex(c.mode);
            spiBits->setValue(c.bits);
            spiOrder->setCurrentIndex(c.lsbFirst);
        }
    }
    emit decoding(on);
    applyBus();
}

/// 由畫面上的選項組成協定設定
BusConfig WavePanel::config() const {
    BusConfig c;
    c.proto = BusConfig::Proto(proto->currentIndex());
    switch (c.proto) {
    case BusConfig::Spi:
        c.mode = spiMode->currentIndex();
        c.bits = spiBits->value();
        c.lsbFirst = spiOrder->currentIndex() == 1;
        break;
    case BusConfig::I2s:
        c.mode = i2sMode->currentIndex();
        c.bits = I2sBitChoices[size_t(i2sBits->currentIndex())];
        break;
    case BusConfig::Can:
        c.baud = CanRates[size_t(canRate->currentIndex())];
        break;
    default:
        break;
    }
    return c;
}

void WavePanel::applyBus() {
    const BusConfig c = config();
    const int needed = int(LogicView::lineNames(c.proto).size());
    std::array<int, 4> lines;
    for (int i = 0; i < 4; i++) lines[size_t(i)] = i < needed ? busCh[size_t(i)]->currentData().toInt() : -1;
    logic->setBus(c, lines);
    framesPanel->restart();
}

// ---------------------------------------------------------------- 匯出

void WavePanel::exportTrace() {
    const QString file = QFileDialog::getSaveFileName(this, "匯出波形", "trace.vcd", "VCD 波形 (*.vcd);;CSV (*.csv)");
    if (file.isEmpty()) return;

    std::vector<TraceChannel> channels;
    u64 endPs = 0;
    logic->with([&](const LogicView::Source& source) {
        if (source.m) {                     // 模擬器
            channels = source.m->trace;
            endPs = source.m->nowPs();
            return;
        }
        endPs = source.safe;                // 實體 LA:只匯出顯示中的通道
        for (const auto& probe : logic->probes()) {
            if (probe.pin) channels.push_back(*source.channel(*probe.pin));
        }
    });

    std::ofstream out(std::filesystem::path(file.toStdWString()), std::ios::binary);
    if (file.endsWith(".csv", Qt::CaseInsensitive)) writeCsv(out, channels);
    else writeVcd(out, channels, endPs);
    out.close();

    if (out) emit message("已匯出 " + file);
    else emit notice("無法寫入 " + file, true);
}
