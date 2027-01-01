// 實體邏輯分析儀視窗:與模擬器無關,可單獨開啟 (mcusim-gui --la)。畫面配置在 lawindow.ui。
#pragma once
#include "framespanel.h"
#include "wavepanel.h"

class QTableWidget;
class QTabWidget;
namespace Ui { class LaWindow; }

class LaWindow : public QWidget {
    Q_OBJECT
public:
    explicit LaWindow(QWidget* parent = nullptr);
    ~LaWindow() override;

    bool openFile(const QString& path);
    bool saveFile(const QString& path);

    RealLa la;

    // .ui 中的元件(測試程式也會使用)
    WavePanel* wave;
    FramesPanel* framesPanel;
    LogicView* logic;
    QPushButton* run;
    std::array<QPushButton*, 8> show8;      // CH1~CH8 顯示開關
    QComboBox *rate, *trigCh;
    QTabWidget* tabs;
    QTableWidget* table;
    QLabel *state, *notice, *device, *ports;

protected:
    void closeEvent(QCloseEvent* e) override;    // 停止擷取;已記錄的波形保留

private:
    std::unique_ptr<Ui::LaWindow> ui;
    double firedPs = -1;                    // 這次擷取的觸發時間;-1 = 尚未觸發
    int ticks = 0;

    void connectControls();
    void startTimers();
    void startOrStop();
    void captureFinished(const QString& error);
    void setChannelVisible(int ch, bool on);
    RealLa::Trigger triggerSettings() const;
    void updateTriggerControls();
    void chooseFileToOpen();
    void chooseFileToSave();

    void refreshState();
    void refreshDevice();
    void refreshMeasure();
    void setNotice(const QString& text, bool error);
};
