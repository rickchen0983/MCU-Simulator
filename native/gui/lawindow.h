// 實體邏輯分析儀視窗:與模擬器無關,可單獨開啟 (mcusim-gui --la)。
#pragma once
#include "wavepanel.h"
class QCloseEvent; class QTableWidget; class QTabWidget;

class LaWindow : public QWidget {
    Q_OBJECT
public:
    explicit LaWindow(QWidget* parent = nullptr);
    RealLa la; WavePanel* wave; LogicView* logic;
    QComboBox *trigCh, *trigEdge, *trigBefore, *trigAfter; QTabWidget* tabs; QTableWidget* table; QLabel *range, *device, *ports;
    bool openFile(const QString& path); bool saveFile(const QString& path);
    QComboBox* rate; QPushButton *run, *show8[8]; QLabel *state, *notice;
protected:
    void closeEvent(QCloseEvent* e) override;                   // 停止擷取;已記錄的波形保留
private:
    double firedPs = -1; int ticks = 0;
    void refreshMeasure(); void refreshDevice();
    void refresh(); void setNotice(const QString& s, bool error);
};
