#pragma once
#include "periph.h"
class Stm32f030 : public Machine {
public:
    Stm32f030();
    u32 analog(int adc, int ch) override;
};
