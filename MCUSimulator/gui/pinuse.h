// 腳位目前被韌體設定成什麼用途:供板子圖決定顏色與標註文字。
#pragma once
#include "simulator.h"
#include <QColor>

enum class PinKind { Unset, Input, Output, I2c, Uart, Spi, Pwm, Analog, Other };

struct PinUse {
    PinKind kind = PinKind::Unset;
    QString text;                       // 標在腳位旁的文字,例如「輸出」、「I2C3 SDA」;未設定時為空
};

/// 顏色說明的一列
struct PinKindStyle { PinKind kind; QColor color; QString name; };

/// 有電時的顏色,依用途區分;順序即顏色說明的排列順序
const std::vector<PinKindStyle>& pinKindStyles();
QColor kindColor(PinKind kind);

/// 不分用途的狀態顏色
namespace PinStateColor {
    inline const QColor Low("#8b959b");         // 沒電 (0)
    inline const QColor Floating("#b5dcf2");    // 浮接:沒有人驅動,也沒有上下拉
    inline const QColor Analog("#8d6fd6");      // 類比:沒有 0/1 之分
}

/// 圓點的顏色:有電 = 用途的顏色,沒電、浮接、類比各有固定顏色
QColor pinColor(const PinUse& use, Level level);

/// 讀取暫存器,判斷腳位用途
PinUse pinUse(Machine& m, PinId pin);
