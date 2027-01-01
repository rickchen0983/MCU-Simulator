#include <stdint.h>
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);

void Reset_Handler(void) {
    uint32_t *s = &_sidata, *d = &_sdata;
    while (d < &_edata) *d++ = *s++;
    for (d = &_sbss; d < &_ebss;) *d++ = 0;
    main();
    for (;;) {}
}
void Default_Handler(void) { for (;;) {} }
#define WEAK(n) void n(void) __attribute__((weak, alias("Default_Handler")))
WEAK(NMI_Handler); WEAK(HardFault_Handler); WEAK(SVC_Handler); WEAK(PendSV_Handler); WEAK(SysTick_Handler);
WEAK(EXTI0_1_IRQHandler); WEAK(EXTI2_3_IRQHandler); WEAK(EXTI4_15_IRQHandler); WEAK(ADC1_IRQHandler);
WEAK(TIM3_IRQHandler); WEAK(TIM6_IRQHandler); WEAK(TIM14_IRQHandler); WEAK(USART1_IRQHandler); WEAK(USART2_IRQHandler);

__attribute__((section(".isr_vector"), used)) void (*const vectors[48])(void) = {
    (void (*)(void))&_estack, Reset_Handler, NMI_Handler, HardFault_Handler,
    [11] = SVC_Handler, [14] = PendSV_Handler, [15] = SysTick_Handler,
    [16 + 5] = EXTI0_1_IRQHandler, [16 + 6] = EXTI2_3_IRQHandler, [16 + 7] = EXTI4_15_IRQHandler,
    [16 + 12] = ADC1_IRQHandler, [16 + 16] = TIM3_IRQHandler, [16 + 17] = TIM6_IRQHandler,
    [16 + 19] = TIM14_IRQHandler, [16 + 27] = USART1_IRQHandler, [16 + 28] = USART2_IRQHandler,
};
