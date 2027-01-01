#pragma once
#include "boardview.h"
#include "lawindow.h"
#include "keilserver.h"
#include <QMainWindow>
class QAction; class QLabel; class QLineEdit; class QListWidget; class QPlainTextEdit; class QComboBox; class QScrollArea; class QTabWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    bool openFile(const QString& path);
    void loadDemo();
    Simulator sim; KeilServer keil{sim}; BoardView* board; LogicView* logic; WavePanel* wave; LaWindow lab;
    QPlainTextEdit* serial; QLineEdit* serialIn; QLabel* notice; QListWidget* diag;
    QComboBox *boards, *port; bool chosen = false;   // chosen:使用者手動選過板子
    QScrollArea* analog;
protected:
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
    void closeEvent(QCloseEvent*) override;
private:
    QAction *aRun, *aStep, *aReset, *aReload, *aOpen, *aDemo; QLabel *status, *regs; QTabWidget* tabs; QComboBox* eol; bool haltOnFault = true, redraw = false;
    QString path, lastRegs; u64 lastPs = 0; qint64 lastWall = 0; double ratio = 0; size_t diagKey = 0;
    void boardChanged(); void updateActions();
    void load(const QByteArray& d, const QString& name);
    void refresh(); void refreshSlow();
    void showNotice(const QString& s, bool error);
};
