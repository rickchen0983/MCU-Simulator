#include "stm32f030.h"

Stm32f030::Stm32f030() {
    chipName = "STM32F030R8"; boardId = "nucleo-f030"; boardName = "Nucleo-F030R8";
    flash.init(0x08000000, 64 * 1024, 0xFF); sram.init(0x20000000, 8 * 1024, 0); sys.init(0x1FFFEC00, 0x1400, 0xFF);
    maxHz = 48000000; zeroWaitHz = 24000000;
    auto sys16 = [&](u32 a, u16 v) { sys.data[a - sys.base] = u8(v); sys.data[a - sys.base + 1] = u8(v >> 8); };
    sys16(0x1FFFF7BA, 1526); sys16(0x1FFFF7B8, 1775); sys16(0x1FFFF7CC, 64); sys16(0x1FFFF800, 0x55AA);

    auto ahb = [](int b) { return Gate{0x14, b, 0x28, 0}; }; auto apb2 = [](int b) { return Gate{0x18, b, 0x0C, 2}; }; auto apb1 = [](int b) { return Gate{0x1C, b, 0x10}; };
    ppb = add<Ppb>(0xE000E000, "PPB");
    rcc = add<RccF0>(0x40021000, "RCC");
    syscfg = add<Syscfg>(0x40010000, "SYSCFG", apb2(0));
    exti = add<Exti>(0x40010400, "EXTI", std::vector<int>{5, 5, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7});
    gpio.assign(6, nullptr);
    const struct { int port, bit; } ports[] = {{0, 17}, {1, 18}, {2, 19}, {3, 20}, {5, 22}};
    for (auto p : ports) gpio[size_t(p.port)] = add<Gpio>(0x48000000 + u32(p.port) * 0x400, std::string("GPIO") + char('A' + p.port), p.port, ahb(p.bit), p.port ? 0u : 0x28000000u, p.port ? 0u : 0x24000000u);
    Usart* u1 = add<Usart>(0x40013800, "USART1", 27, apb2(14));
    Usart* u2 = add<Usart>(0x40004400, "USART2", 28, apb1(17));
    usarts = {u1, u2};
    auto tim = [&](const char* n, u32 base, Gate g, TimerCfg c) { timers.push_back(add<Timer>(base, n, c, g)); return timers.back(); };
    Timer* t1 = tim("TIM1", 0x40012C00, apb2(11), {4, 13, 14, true, true});
    Timer* t3 = tim("TIM3", 0x40000400, apb1(1), {4, 16, 16});
    tim("TIM6", 0x40001000, apb1(4), {0, 17, 17});
    Timer* t14 = tim("TIM14", 0x40002000, apb1(8), {1, 19, 19});
    Timer* t15 = tim("TIM15", 0x40014000, apb2(16), {2, 20, 20, true, true});
    Timer* t16 = tim("TIM16", 0x40014400, apb2(17), {1, 21, 21, true, true});
    Timer* t17 = tim("TIM17", 0x40014800, apb2(18), {1, 22, 22, true, true});
    add<Adc>(0x40012400, "ADC", apb2(9));
    flashCtl = add<FlashF0>(0x40022000, "FLASH");
    add<Iwdg>(0x40003000, "IWDG");
    add<Crc>(0x40023000, "CRC", ahb(6));
    add<Periph>(0x40007000, "PWR", apb1(28));
    add<Dbgmcu>(0x40015800, "DBGMCU", 0x10006440u);
    add<Stub>(0x40020000, "DMA1", ahb(0)); add<Stub>(0x40013000, "SPI1", apb2(12)); add<Stub>(0x40003800, "SPI2", apb1(14));
    add<Stub>(0x40005400, "I2C1", apb1(21)); add<Stub>(0x40005800, "I2C2", apb1(22)); add<Stub>(0x40002800, "RTC"); add<Stub>(0x40002C00, "WWDG", apb1(11));

    constexpr int A = 0, B = 1, C = 2;
    pinFunctions = {
        {A, 6, 1, t3, 0}, {B, 4, 1, t3, 0}, {C, 6, 0, t3, 0}, {A, 7, 1, t3, 1}, {B, 5, 1, t3, 1}, {C, 7, 0, t3, 1},
        {B, 0, 1, t3, 2}, {C, 8, 0, t3, 2}, {B, 1, 1, t3, 3}, {C, 9, 0, t3, 3},
        {A, 4, 4, t14, 0}, {A, 7, 4, t14, 0}, {B, 1, 0, t14, 0},
        {A, 8, 2, t1, 0}, {A, 9, 2, t1, 1}, {A, 10, 2, t1, 2}, {A, 11, 2, t1, 3},
        {A, 2, 0, t15, 0}, {A, 3, 0, t15, 1}, {B, 14, 1, t15, 0}, {B, 15, 1, t15, 1},
        {A, 6, 5, t16, 0}, {B, 8, 2, t16, 0}, {A, 7, 5, t17, 0}, {B, 9, 2, t17, 0},
        {A, 9, 1, u1, 0}, {B, 6, 0, u1, 0}, {A, 10, 1, u1, 1}, {B, 7, 0, u1, 1},
        {A, 2, 1, u2, 0}, {A, 14, 1, u2, 0}, {A, 3, 1, u2, 1}, {A, 15, 1, u2, 1},
    };
    gpio[2]->ext[13] = Level::High;                                 // Nucleo:PC13 按鍵外部上拉
    for (int i = 0; i < 16; i++) analogInputs.push_back({"IN" + std::to_string(i), i < 8 ? A : i < 10 ? B : C, i < 8 ? i : i < 10 ? i - 8 : i - 10, {{1, i}}});
    finish();
}
u32 Stm32f030::analog(int adc, int ch) {
    if (ch == 16) return 1775;
    if (ch == 17) return 1526;
    return Machine::analog(adc, ch);
}
