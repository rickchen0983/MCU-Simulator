// 波形面板:工具列、協定設定與波形。主視窗(模擬)與實體 LA 視窗各用一份。畫面配置在 wavepanel.ui。
#pragma once
#include "logicview.h"

#include <QWidget>
#include <array>
#include <memory>

class FramesPanel;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
namespace Ui { class WavePanel; }

class WavePanel : public QWidget {
    Q_OBJECT
public:
    explicit WavePanel(QWidget* parent = nullptr);
    ~WavePanel() override;

    // 使用前必須先指定清單與波形來源(模擬器或實體 LA)
    void setup(Simulator& sim, FramesPanel* framesPanel);
    void setup(RealLa& la, FramesPanel* framesPanel);

    void channelsChanged();                 // 通道的接線改變
    void restart();                         // 開始新的記錄:取消暫停與游標,跟隨最新
    void tick();                            // 定期呼叫,更新解析清單

    // .ui 中的元件(測試程式也會使用)
    LogicView* logic;
    QPushButton* hold;
    QComboBox* proto;
    std::array<QComboBox*, 4> busCh;        // 各訊號所在的通道
    QComboBox *spiMode, *spiOrder, *i2sMode, *i2sBits, *canRate;
    QSpinBox* spiBits;

signals:
    void notice(const QString& text, bool error);
    void message(const QString& text);
    void decoding(bool on);                 // 開啟或關閉協定解析

private:
    std::unique_ptr<Ui::WavePanel> ui;
    std::array<QLabel*, 4> busLabel;
    FramesPanel* framesPanel = nullptr;

    void connectToolbar();
    void connectProtocolSettings();
    BusConfig config() const;
    void fillBusChannels();
    void chooseProtocol();
    void applyBus();
    void exportTrace();
};
