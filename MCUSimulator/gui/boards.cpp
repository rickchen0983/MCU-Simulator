#include "boards.h"
#include <map>

void Ink::text(QRectF r, int al, const QString& s, double h, const QColor& c, bool bold) {
    p.save(); p.translate(r.topLeft()); const double k = h / 10; p.scale(k, k);          // 先以 10 倍大小排字,避免小字級失真
    f.setPixelSize(10); f.setBold(bold); p.setFont(f); p.setPen(c);
    p.drawText(QRectF(0, 0, r.width() / k, r.height() / k), al | Qt::TextDontClip, s); p.restore();
}
double Ink::textWidth(const QString& s, double h, bool bold) const {
    QFont font = f;
    font.setPixelSize(10); font.setBold(bold);
    return QFontMetricsF(font).horizontalAdvance(s) * h / 10;
}
void Ink::chip(QPointF c, double s, const QString& a, const QString& b, double angle) {
    p.save(); p.translate(c); p.rotate(angle); p.setPen(QPen(QColor("#9aa4aa"), 0.3));
    const int n = int(s * 1.5); const double h = s / 2 + 1;
    for (int i = 0; i < n; i++) { const double o = (i - (n - 1) / 2.0) * 0.55; p.drawLine(QPointF(o, -h), QPointF(o, h)); p.drawLine(QPointF(-h, o), QPointF(h, o)); }
    p.setPen(Qt::NoPen); p.setBrush(body); p.drawRoundedRect(QRectF(-s / 2, -s / 2, s, s), .4, .4); p.restore();
    text({c.x() - 8, c.y() - 2.5, 16, 2.4}, Qt::AlignCenter, a, 1.9, pale); text({c.x() - 8, c.y(), 16, 2.4}, Qt::AlignCenter, b, 1.9, pale);
}

namespace {
std::optional<PinId> pid(const QString& s) { int p, n; if (Machine::parsePin(s.toStdString(), p, n)) return PinId{p, n}; return std::nullopt; }
PinId P(const char* s) { return *pid(s); }
QPolygonF box(double x, double y, double w, double h) { return QPolygonF(QRectF(x, y, w, h)); }
void pcb(Ink& k, QRectF r, const QColor& c) { k.p.setPen(QPen(Ink::silk, 0.3)); k.p.setBrush(c); k.p.drawRoundedRect(r, 2, 2); }
void usb(Ink& k, QRectF r, const QString& s, QRectF at) { k.p.setPen(QPen(Ink::silk, 0.25)); k.p.setBrush(QColor("#c3cacf")); k.p.drawRect(r); k.text(at, Qt::AlignCenter, s, 1.9, Ink::silk); }
constexpr double Pitch = 2.54;

// 腳位對應取自 Zephyr 專案的 nucleo_f030r8 連接器定義 (st_morpho_connector.dtsi / arduino_r3_connector.dtsi)
BoardDef nucleo() {
    static const char* cn7[] = {"PC10", "PC11", "PC12", "PD2", "VDD", "E5V", "BOOT0", "GND", "PF6", "", "PF7", "IOREF", "PA13", "RESET", "PA14", "3V3", "PA15", "5V", "GND",
        "GND", "PB7", "GND", "PC13", "VIN", "PC14", "", "PC15", "PA0", "PF0", "PA1", "PF1", "PA4", "VBAT", "PB0", "PC2", "PC1", "PC3", "PC0"};
    static const char* cn10[] = {"PC9", "PC8", "PB8", "PC6", "PB9", "PC5", "AVDD", "U5V", "GND", "", "PA5", "PA12", "PA6", "PA11", "PA7", "PB12", "PB6", "PB11", "PC7",
        "GND", "PA9", "PB2", "PA8", "PB1", "PB10", "PB15", "PB4", "PB14", "PB5", "PB13", "PB3", "AGND", "PA10", "PC4", "PA2", "PF5", "PA3", "PF4"};
    struct Ard { const char *d, *p; };
    static const Ard cn6[] = {{"NC", ""}, {"IOREF", ""}, {"RST", ""}, {"3V3", ""}, {"5V", ""}, {"GND", ""}, {"GND", ""}, {"VIN", ""}};
    static const Ard cn8[] = {{"A0", "PA0"}, {"A1", "PA1"}, {"A2", "PA4"}, {"A3", "PB0"}, {"A4", "PC1"}, {"A5", "PC0"}};
    static const Ard cn5[] = {{"D15", "PB8"}, {"D14", "PB9"}, {"AREF", ""}, {"GND", ""}, {"D13", "PA5"}, {"D12", "PA6"}, {"D11", "PA7"}, {"D10", "PB6"}, {"D9", "PC7"}, {"D8", "PA9"}};
    static const Ard cn9[] = {{"D7", "PA8"}, {"D6", "PB10"}, {"D5", "PB4"}, {"D4", "PB5"}, {"D3", "PB3"}, {"D2", "PA10"}, {"D1", "PA2"}, {"D0", "PA3"}};
    BoardDef b; auto& v = b.pins;
    b.id = "nucleo-f030"; b.world = {-14, -2, 127, 87}; b.legend = {91, -1, 20, 37}; b.analyzer = {91, 38, 20, 46};
    const double y0 = 33;
    for (int i = 0; i < 38; i++) {
        const double y = y0 + (i / 2) * Pitch; const bool odd = i % 2 == 0;
        v.push_back({cn7[i], pid(cn7[i]), {odd ? 2.6 : 5.14, y}, odd ? Qt::AlignLeft : Qt::AlignRight, "CN7", i + 1, {}});
        v.push_back({cn10[i], pid(cn10[i]), {odd ? 64.86 : 67.4, y}, odd ? Qt::AlignLeft : Qt::AlignRight, "CN10", i + 1, {}});
    }
    auto ard = [&](const Ard* a, int n, const char* cn, double x, double y, Qt::Alignment s) { for (int i = 0; i < n; i++) v.push_back({a[i].d, pid(a[i].p), {x, y + i * Pitch}, s, cn, i + 1, {}}); };
    ard(cn6, 8, "CN6", 18.4, y0 + 1.9, Qt::AlignRight); ard(cn8, 6, "CN8", 18.4, y0 + 25.2, Qt::AlignRight);
    ard(cn5, 10, "CN5", 51.6, y0 - 1.5, Qt::AlignLeft); ard(cn9, 8, "CN9", 51.6, y0 + 26.5, Qt::AlignLeft);
    b.buttons = {{box(24, 28.5, 6, 6), P("PC13"), Level::Low, Level::High, "B1 (PC13)", {20, 25.5, 14, 2.6}, QColor("#2f74d0"), true}};
    b.reset = {34, 28.5, 6, 6};
    b.leds = {{{42, 22.8}, P("PA5"), QColor("#2fd35f"), "LD2 (PA5)"}};
    b.demoProbes = {P("PA5"), P("PA6"), P("PA2")};
    b.paint = [](Ink& k) {
        pcb(k, {0, 0, 70, 82.5}, QColor("#f3f5f6"));
        k.p.setPen(QPen(Ink::silk, 0.25, Qt::DashLine)); k.p.drawLine(QPointF(0, 20), QPointF(70, 20));
        usb(k, {30.5, -1, 9, 7}, "USB ST-LINK", {24, 6.5, 22, 3});
        k.p.setBrush(Ink::body); k.p.setPen(Qt::NoPen); k.p.drawRoundedRect(QRectF(31, 10.5, 8, 8), .4, .4);
        k.text({3, 4, 24, 4}, Qt::AlignLeft, "NUCLEO-F030R8", 2.6, Ink::dark, true);
        k.text({3, 8, 24, 3}, Qt::AlignLeft, "示意圖,比例與實物略有不同", 1.7, Ink::silk);
        k.chip({33, 53}, 9, "STM32", "F030R8", 45);
    };
    return b;
}

// STM32L476G-DISCO (MB1184):把實體板轉 90 度,使玻璃 LCD 為水平;P1 在左、P2 在右
BoardDef l476() {
    static const char* p1[] = {"3V3", "GND", "2V5", "GND", "3V", "BOOT0", "PB3", "PB2", "PE8", "PA0", "PA5", "PA1", "PA2", "PA3", "PB6", "PB7", "PD0", "NC", "GND", "GND"};
    static const char* p2[] = {"5V_U", "GND", "5V_I", "VUSB", "5V", "GND", "PC14", "PC15", "PH0", "PH1", "NRST", "GND", "PE11", "PE10", "PE12", "PE13", "PE14", "PE15", "GND", "GND"};
    static const char* in[][2] = {{"PD5", "VCP TX"}, {"PD6", "VCP RX"}, {"PD1", "SPI2 SCK"}, {"PD3", "SPI2 MISO"}, {"PD4", "SPI2 MOSI"}, {"PD7", "陀螺儀 CS"}, {"PE0", "加速度 CS"}, {"PC0", "磁力計 CS"}, {"PB10", "I2C2 SCL"}, {"PB11", "I2C2 SDA"}};
    BoardDef b; b.id = "l476g-disco"; b.world = {-9, -2, 122, 87}; b.legend = {91, -1, 20, 37}; b.analyzer = {91, 38, 20, 46};
    for (int i = 0; i < 20; i++) {
        b.pins.push_back({p1[i], pid(p1[i]), {3, 31 + i * Pitch}, Qt::AlignRight, "P1", i + 1, {}});
        b.pins.push_back({p2[i], pid(p2[i]), {59, 31 + i * Pitch}, Qt::AlignLeft, "P2", i + 1, {}});
    }
    for (int i = 0; i < 10; i++) b.pins.push_back({in[i][0], pid(in[i][0]), {81.5, 36 + i * 4.0}, Qt::AlignLeft, "板上訊號", i + 1, QString::fromUtf8(in[i][1])});
    b.glass = {10, 11.5, 42, 14};
    // 搖桿:中心與四個方向
    const QPointF c(39, 62); const double r = 2.6, R = 7.2;
    auto arm = [&](double ang) { QPolygonF q; for (auto [d, a] : {std::pair{r, -45.0}, {R, -38.0}, {R, 38.0}, {r, 45.0}}) { const double t = (ang + a) * M_PI / 180; q << c + QPointF(d * std::cos(t), d * std::sin(t)); } return q; };
    QPolygonF mid; for (int i = 0; i < 24; i++) mid << c + QPointF(r * std::cos(i * M_PI / 12), r * std::sin(i * M_PI / 12));
    const QColor blue("#35a7e0");
    b.buttons = {{mid, P("PA0"), Level::High, Level::Z, "中鍵 (PA0)", {}, blue, false}, {arm(180), P("PA1"), Level::High, Level::Z, "左 (PA1)", {}, blue, false}, {arm(0), P("PA2"), Level::High, Level::Z, "右 (PA2)", {}, blue, false},
        {arm(-90), P("PA3"), Level::High, Level::Z, "上 (PA3)", {}, blue, false}, {arm(90), P("PA5"), Level::High, Level::Z, "下 (PA5)", {}, blue, false}};
    b.reset = {17, 59, 6, 6};
    b.leds = {{{24, 71.5}, P("PB2"), QColor("#ff4a3d"), "LD4 (PB2)"}, {{24, 75.5}, P("PE8"), QColor("#2fd35f"), "LD5 (PE8)"}};
    b.demoProbes = {P("PB2"), P("PE8"), P("PD5"), P("PD1"), P("PD4"), P("PD3")};
    b.paint = [c](Ink& k) {
        pcb(k, {0, 0, 62, 82.5}, QColor("#e9f0f7"));
        usb(k, {26.5, -1, 9, 5}, "USB ST-LINK", {38, 0.6, 16, 3}); usb(k, {27, 79.5, 8, 4}, "USB USER", {36, 79.4, 14, 3});
        k.text({2, 2, 24, 4}, Qt::AlignLeft, "STM32L476G-DISCO", 2.3, Ink::dark, true); k.text({2, 5.4, 30, 3}, Qt::AlignLeft, "示意圖(實體板轉 90 度)", 1.7, Ink::silk);
        k.chip({31, 43}, 12, "STM32", "L476VG");
        k.text({c.x() - 8, c.y() - 10.2, 16, 2.4}, Qt::AlignCenter, "B2 搖桿", 1.9, Ink::dark);
        k.p.setPen(QPen(Ink::silk, 0.2)); k.p.setBrush(QColor("#d5dade")); k.p.drawRoundedRect(QRectF(c.x() - 7.6, c.y() - 7.6, 15.2, 15.2), 1, 1);
        k.p.setBrush(QColor("#f6f7f8")); k.p.drawRoundedRect(QRectF(64.5, 29, 20, 46.5), 1, 1);
        k.text({64.5, 30, 20, 2.6}, Qt::AlignCenter, "板上訊號(無排針)", 1.8, Ink::dark);
    };
    return b;
}

// STM32F746G-DISCO (MB1191):正面為螢幕;背面的 Arduino 接頭攤開畫在下方
BoardDef f746() {
    struct A { const char *d, *p; };
    static const A cn7[] = {{"D15", "PB8"}, {"D14", "PB9"}, {"AREF", ""}, {"GND", ""}, {"D13", "PI1"}, {"D12", "PB14"}, {"D11", "PB15"}, {"D10", "PA8"}, {"D9", "PA15"}, {"D8", "PI2"}};
    static const A cn4[] = {{"D7", "PI3"}, {"D6", "PH6"}, {"D5", "PI0"}, {"D4", "PG7"}, {"D3", "PB4"}, {"D2", "PG6"}, {"D1", "PC6"}, {"D0", "PC7"}};
    static const A cn6[] = {{"NC", ""}, {"IOREF", ""}, {"RST", ""}, {"3V3", ""}, {"5V", ""}, {"GND", ""}, {"GND", ""}, {"VIN", ""}};
    static const A cn5[] = {{"A0", "PA0"}, {"A1", "PF10"}, {"A2", "PF9"}, {"A3", "PF8"}, {"A4", "PF7"}, {"A5", "PF6"}};
    static const A in[] = {{"VCP TX", "PA9"}, {"VCP RX", "PB7"}, {"觸控 SCL", "PH7"}, {"觸控 SDA", "PH8"}, {"觸控 INT", "PI13"}, {"B1", "PI11"}, {"背光", "PK3"}, {"LCD_DISP", "PI12"}};
    BoardDef b; b.id = "f746g-disco"; b.world = {-3, -2, 116, 100}; b.legend = {92, 2, 20, 37}; b.analyzer = {92, 50, 20, 46};
    auto row = [&](const A* a, int n, const char* cn, double x, double y, double dx) { for (int i = 0; i < n; i++) b.pins.push_back({QString::fromUtf8(a[i].d), pid(a[i].p), {x + i * dx, y}, Qt::AlignTop, cn, i + 1, a[i].p}); };
    row(cn7, 10, "CN7", 5, 66, 4.5); row(cn4, 8, "CN4", 53, 66, 4.5); row(cn6, 8, "CN6", 5, 78.5, 4.5); row(cn5, 6, "CN5", 53, 78.5, 4.5); row(in, 8, "板上訊號", 7, 91, 9.6);
    b.screen = {4, 4, 80, 80.0 * 272 / 480};
    b.buttons = {{box(60, 51.2, 5, 5), P("PI11"), Level::High, Level::Low, "B1 (PI11)", {47, 52.4, 12, 2.6}, QColor("#2f74d0"), true}};
    b.reset = {79, 51.2, 5, 5};
    b.leds = {{{26, 53.7}, P("PI1"), QColor("#2fd35f"), "LD1 (PI1)"}};
    b.demoProbes = {P("PI1"), P("PB4"), P("PA9"), P("PH7"), P("PH8")};
    b.paint = [](Ink& k) {
        pcb(k, {0, 0, 88, 58}, QColor("#dfe9f2"));
        k.p.setPen(Qt::NoPen); k.p.setBrush(QColor("#11171b")); k.p.drawRoundedRect(QRectF(2.5, 2.5, 83, 48.3), 1, 1);
        k.text({2.5, 54.4, 30, 3}, Qt::AlignLeft, "STM32F746G-DISCO", 1.9, Ink::dark, true);
        k.p.setPen(QPen(Ink::silk, 0.25, Qt::DashLine)); k.p.setBrush(QColor("#eef3f7")); k.p.drawRoundedRect(QRectF(0, 59.2, 88, 37.8), 1, 1);
        k.p.setPen(Qt::NoPen);
    };
    return b;
}
}
const BoardDef& boardDef(const std::string& id) {
    static const std::map<std::string, BoardDef> all = [] { std::map<std::string, BoardDef> m; for (auto* f : {nucleo, l476, f746}) { BoardDef b = f(); m[b.id] = std::move(b); } return m; }();
    return all.at(id);
}
