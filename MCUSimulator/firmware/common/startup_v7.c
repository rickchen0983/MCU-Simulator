/* Cortex-M4F / M7F 共用啟動碼:向量表由連結腳本放在 Flash 開頭,未使用的中斷進入 Default_Handler。
 * 使用 CMSIS 的中斷名稱;要處理中斷時,在程式中定義同名函式並以 NVIC 或 SCB->VTOR 設定即可。 */
#include <stdint.h>
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);
void SystemInit(void) __attribute__((weak));

void SystemInit(void)
{
}

void Reset_Handler(void)
{
    *(volatile uint32_t *)0xE000ED88 |= 0xF << 20; /* 啟用 FPU */
    __asm volatile("dsb\n isb");
    uint32_t *s = &_sidata, *d = &_sdata;
    while (d < &_edata)
    {
        *d++ = *s++;
    }
    for (d = &_sbss; d < &_ebss;)
    {
        *d++ = 0;
    }
    SystemInit();
    main();
    for (;;)
    {
    }
}

void Default_Handler(void)
{
    for (;;)
    {
    }
}

#define WEAK(n) void n(void) __attribute__((weak, alias("Default_Handler")))
WEAK(NMI_Handler);
WEAK(HardFault_Handler);
WEAK(MemManage_Handler);
WEAK(BusFault_Handler);
WEAK(UsageFault_Handler);
WEAK(SVC_Handler);
WEAK(DebugMon_Handler);
WEAK(PendSV_Handler);
WEAK(SysTick_Handler);
WEAK(IRQ_Dispatch);
__attribute__((section(".isr_vector"), used)) void (*const vectors[16 + 98])(void) = {
    (void (*)(void))&_estack,
    Reset_Handler,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    0,
    0,
    0,
    0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,
    [16 ... 16 + 97] = IRQ_Dispatch,
};
