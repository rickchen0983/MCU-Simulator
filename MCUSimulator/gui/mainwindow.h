// 主視窗:開發板、序列埠、CPU 狀態、診斷與波形。畫面配置在 mainwindow.ui。
#pragma once
#include "boardview.h"
#include "framespanel.h"
#include "keilserver.h"
#include "lawindow.h"

#include <QMainWindow>

class QPlainTextEdit;
class QScrollArea;
namespace Ui { class MainWindow; }

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    bool openFile(const QString& path);
    void loadDemo();
    bool insertCard(const QString& source);  // 資料夾或映像檔;空字串表示退卡

    Simulator sim;
    KeilServer keil{sim};
    LaWindow lab;                           // 實體 LA 的獨立視窗
    bool chosen = false;                    // 使用者手動選過板子

    // .ui 中的元件(測試程式也會使用)
    BoardView* board;
    WavePanel* wave;
    LogicView* logic;
    FramesPanel* framesPanel;
    QPlainTextEdit* serial;
    QLineEdit* serialIn;
    QLabel* notice;
    QComboBox* boards;
    QScrollArea* analog;

protected:
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    struct CpuSnapshot;                     // 某一瞬間的 CPU 狀態

    std::unique_ptr<Ui::MainWindow> ui;
    QLabel* status;                         // 狀態列右側的文字
    QString cardPath;                       // SD 卡內容的來源;空字串 = 未插卡
    QString firmwareName;
    QString path;                           // 目前的韌體檔案;示範韌體為空
    bool redrawPending = false;

    // 速度顯示
    u64 lastPs = 0;
    qint64 lastWallMs = 0;
    double ratio = 0;

    // 內容沒有改變時不重畫
    QString lastRegs;
    size_t lastDiagKey = 0;

    void setupWidgets();
    void setupCardMenu();
    void saveCard();
    void connectActions();
    void connectSimulator();
    void startTimers();

    void chooseFirmware();
    void load(const QByteArray& firmware, const QString& name);
    void runOrPause();
    void reset();
    void sendSerial();
    void showLaWindow();

    void boardChanged();
    void buildAnalogPage();
    void simulationStopped(const QString& reason, bool error);
    void keilConnectionChanged(bool connected);
    void updateActions();

    void refresh();                         // 板子、波形、序列埠
    void refreshSlow();                     // 狀態列、CPU、診斷
    CpuSnapshot takeSnapshot();
    void showStatus(const CpuSnapshot& s);
    void showCpu(const CpuSnapshot& s);
    void showDiagnostics(const CpuSnapshot& s);
    QString addressText(u32 address) const;
    void showNotice(const QString& text, bool error);
    void showSuccess(const QString& text);  // 綠色;尚未執行時加上「按執行開始」
};
