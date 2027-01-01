// 各開發板的示意圖定義:腳位、按鍵、LED、顯示器與外觀。座標單位為 mm。
#pragma once
#include "simulator.h"
#include <QPainter>
#include <functional>

struct BoardPin {
    QString label; std::optional<PinId> id;     // 電源等腳位沒有 id
    QPointF pos; Qt::Alignment side;            // 標籤在腳位的哪一側
    QString connector; int number;
    QString sub;                                // 第二行標籤(橫排)或功能說明(板上訊號)
};
/// 以 mm 座標畫圖與文字
struct Ink {
    QPainter& p; QFont f; QColor outside;
    static inline const QColor dark{"#26323a"}, silk{"#8a97a0"}, body{"#20262a"}, pale{"#d7dde0"};
    void text(QRectF r, int al, const QString& s, double h, const QColor& c, bool bold = false);
    double textWidth(const QString& s, double h, bool bold = false) const;
    void chip(QPointF c, double size, const QString& a, const QString& b, double angle = 0);
};
struct BoardDef {
    std::string id; QRectF world, analyzer;
    QRectF legend;                              // 腳位顏色說明的位置
    std::vector<BoardPin> pins;
    struct Button { QPolygonF area; PinId pin; Level active, idle; QString label; QRectF labelAt; QColor color; bool round; };
    std::vector<Button> buttons;
    struct Led { QPointF pos; PinId pin; QColor color; QString label; };
    std::vector<Led> leds;
    QRectF reset, screen, glass;                // screen:彩色觸控螢幕;glass:段式 LCD
    std::function<void(Ink&)> paint;
    std::vector<PinId> demoProbes;
};
const BoardDef& boardDef(const std::string& id);
