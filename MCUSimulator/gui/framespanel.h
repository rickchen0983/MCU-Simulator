// 協定解析清單:列出每次傳輸,可搜尋並跳到波形上的位置。畫面配置在 framespanel.ui。
#pragma once
#include "logicview.h"

#include <QWidget>
#include <memory>

class QLabel;
class QLineEdit;
class QTreeWidget;
namespace Ui { class FramesPanel; }

class FramesPanel : public QWidget {
    Q_OBJECT
public:
    explicit FramesPanel(QWidget* parent = nullptr);
    ~FramesPanel() override;

    void setLogicView(LogicView* view);     // 資料來源;使用前必須先呼叫
    void restart();                         // 協定設定改變:清空後重新列出
    void refresh();                         // 加入新的傳輸
    bool find(int step);                    // 從目前位置往後 (1) 或往前 (-1) 搜尋全部解析結果

    // .ui 中的元件(測試程式也會使用)
    QTreeWidget* frames;
    QLineEdit* search;
    QLabel* found;

private:
    static constexpr int MaxRows = 2000;    // 清單最多保留的筆數

    std::unique_ptr<Ui::FramesPanel> ui;
    LogicView* logic = nullptr;
    qint64 foundAt = -1;                    // 上次搜尋到的位置
    size_t shownFrames = 0;                 // 已列出的筆數
    size_t shownCount = 0;                  // 最後一筆已列出的資料數

    void showOnWave(double startPs, double endPs);
    void copySelection();
};
