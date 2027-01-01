// 波形面板:工具列、I2C/SPI 解析設定、波形與解析清單。主視窗(模擬)與實體 LA 視窗各用一份。
#pragma once
#include "logicview.h"
#include <QWidget>
class QComboBox; class QLabel; class QLineEdit; class QPushButton; class QSpinBox; class QTreeWidget;

class WavePanel : public QWidget {
    Q_OBJECT
public:
    explicit WavePanel(LogicView* view, QWidget* parent = nullptr);
    LogicView* logic; QPushButton* hold;
    QWidget* framesBox; QTreeWidget* frames;                    // 搜尋列與解析清單;由使用者放到自己的版面
    QLineEdit* search; QLabel* found;
    bool find(int step);                                        // 從目前位置往後 (1) 或往前 (-1) 搜尋全部解析結果
    QComboBox *proto, *busCh[4], *spiMode, *spiOrder, *i2sMode, *i2sBits, *canRate; QSpinBox* spiBits;
    void channelsChanged();
    void restart();                                             // 開始新的記錄:取消暫停與游標,跟隨最新
    void tick();                                                // 定期呼叫,更新解析清單
signals:
    void notice(const QString& text, bool error);
    void message(const QString& text);
    void decoding(bool on);
private:
    QLabel* info; QWidget *busBar, *busLabel[4], *spiOnly, *i2sOnly, *canOnly; qint64 at = -1; size_t shownFrames = 0, shownCount = 0;
    BusConfig config() const; void fillBusChannels(); void applyBus(); void chooseProtocol(); void refreshFrames(); void exportTrace();
};
