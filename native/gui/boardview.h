// 板子示意圖與邏輯分析儀接線。座標單位為 mm。
#pragma once
#include "boards.h"
#include <QImage>
#include <QWidget>

class BoardView : public QWidget {
    Q_OBJECT
public:
    explicit BoardView(QWidget* parent = nullptr);
    void setSimulator(Simulator& s);            // 使用前必須先呼叫
    QSize sizeHint() const override { return {760, 560}; }
    QSize minimumSizeHint() const override { return {460, 340}; }
    void refresh();                             // 讀取目前電位並重畫
    QPoint pinPoint(PinId id) const;            // 腳位在視窗中的位置
    QPoint channelPoint(int ch) const;
    QPoint buttonPoint(int i = 0) const;
    QPoint screenPoint(int x, int y) const;     // 彩色螢幕的像素位置
    const BoardDef& def() const { return *d; }
signals:
    void hint(const QString& text);
    void resetClicked();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void leaveEvent(QEvent*) override;
private:
    struct Live { Level level = Level::Z; int mode = 0; QString detail; };
    Simulator* sim = nullptr;
    const BoardDef* d = nullptr; std::vector<Live> live;
    std::vector<double> duty; std::array<u16, 6> digits{}; int bars = 0; bool glassOn = false, screenOn = false, touching = false; QImage screen;
    int pressed = -1, hoverBtn = -1;
    int hoverPin = -1, hoverCh = -1, dragCh = -1, dragPin = -1;
    QPointF dragPos;
    QTransform map() const; QPointF chPos(int ch) const;
    int pinAt(QPointF mm) const; int channelAt(QPointF mm) const;
    void setBoard(); void setButton(int i); int buttonAt(QPointF mm) const;
    void touch(QPointF mm, bool down);
    void paintGlass(Ink& k) const;
    QString describe(int i) const;
    void drawWire(QPainter& p, QPointF from, QPointF to, const QColor& c, bool dashed) const;
};
