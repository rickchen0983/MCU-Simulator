#include "pinuse.h"
#include "periph.h"
#include "periph_stm32.h"

const std::vector<PinKindStyle>& pinKindStyles() {
    static const std::vector<PinKindStyle> styles = {
        {PinKind::Output, QColor("#2fbf5b"), "GPIO 輸出"},
        {PinKind::Input,  QColor("#f2c230"), "GPIO 輸入"},
        {PinKind::I2c,    QColor("#3b8eea"), "I2C"},
        {PinKind::Uart,   QColor("#f5822a"), "UART 序列埠"},
        {PinKind::Spi,    QColor("#e0509a"), "SPI"},
        {PinKind::Pwm,    QColor("#22b8b0"), "計時器 / PWM"},
        {PinKind::Other,  QColor("#a9714b"), "其他功能"},
    };
    return styles;
}

QColor kindColor(PinKind kind) {
    for (const PinKindStyle& s : pinKindStyles())
        if (s.kind == kind) return s.color;
    return kind == PinKind::Analog ? PinStateColor::Analog : PinStateColor::Floating;
}

QColor pinColor(const PinUse& use, Level level) {
    if (use.kind == PinKind::Analog) return PinStateColor::Analog;
    if (level == Level::High) return kindColor(use.kind);
    if (level == Level::Low) return PinStateColor::Low;
    return PinStateColor::Floating;
}

namespace {
enum GpioMode { InputMode = 0, OutputMode = 1, AlternateMode = 2, AnalogMode = 3 };
constexpr u32 Pupdr = 0x0C;             // 上下拉
constexpr u32 Ascr = 0x2C;              // L4:腳位接到 ADC 的類比開關

bool usesInterrupt(Machine& m, PinId pin) {
    constexpr u32 Imr = 0;
    return m.exti && m.syscfg && (m.exti->reg(Imr) >> pin.pin & 1) && m.syscfg->port(pin.pin) == pin.port;
}

/// 輸入是重置後的預設值,暫存器上與「沒設定」相同。
/// 有上下拉、中斷或外部訊號時,才視為有在使用的輸入。
bool isUsedInput(Machine& m, Gpio& gpio, PinId pin) {
    const bool hasPull = gpio.reg(Pupdr) >> pin.pin * 2 & 3;
    const bool hasSignal = gpio.ext[size_t(pin.pin)] != Level::Z;
    return hasPull || hasSignal || usesInterrupt(m, pin);
}

/// L4 重置後的預設值就是類比模式,此時要看類比開關是否接通
bool isUsedAnalog(Gpio& gpio, PinId pin) {
    return gpio.resetMode(pin.pin) != AnalogMode || (gpio.reg(Ascr) >> pin.pin & 1);
}

PinKind kindOf(Periph* periph) {
    if (dynamic_cast<I2c*>(periph)) return PinKind::I2c;
    if (dynamic_cast<Usart*>(periph)) return PinKind::Uart;
    if (dynamic_cast<Spi*>(periph)) return PinKind::Spi;
    if (dynamic_cast<Timer*>(periph)) return PinKind::Pwm;
    return PinKind::Other;
}

bool isDebugPin(const Machine& m, PinId pin, int af) {
    if (af != 0) return false;
    const bool swd = pin.port == 0 && (pin.pin == 13 || pin.pin == 14);
    const bool jtag = (pin.port == 0 && pin.pin == 15) || (pin.port == 1 && (pin.pin == 3 || pin.pin == 4));
    return swd || (jtag && m.boardId != "nucleo-f030");         // Cortex-M0 沒有 JTAG
}

PinUse alternateUse(Machine& m, Gpio& gpio, PinId pin) {
    if (const PinFunction* f = m.function(pin.port, pin.pin))
        return {kindOf(f->periph), QString::fromStdString(functionName(*f))};
    const int af = gpio.af(pin.pin);
    return {PinKind::Other, isDebugPin(m, pin, af) ? QStringLiteral("除錯") : QStringLiteral("AF%1").arg(af)};
}
}

PinUse pinUse(Machine& m, PinId pin) {
    Gpio& gpio = *m.gpio[size_t(pin.port)];
    switch (gpio.mode(pin.pin)) {
    case OutputMode:    return {PinKind::Output, "輸出"};
    case AlternateMode: return alternateUse(m, gpio, pin);
    case AnalogMode:    return isUsedAnalog(gpio, pin) ? PinUse{PinKind::Analog, "類比"} : PinUse{};
    default:            return isUsedInput(m, gpio, pin) ? PinUse{PinKind::Input, "輸入"} : PinUse{};
    }
}
