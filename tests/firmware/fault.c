/* 由 run_tests.py 設定 mode 後執行,檢查錯誤情境 */
#include "stm32f030.h"
volatile uint32_t mode, hf, csr;
void HardFault_Handler(void) { hf++; if (mode == 9) (void)REG(0x60000000); for (;;) __asm volatile("bkpt 2"); }
int main(void) {
    csr = RCC_CSR; RCC_CSR |= 1u << 24;
    __asm volatile("bkpt 0");                     /* 測試程式在此填入 mode */
    switch (mode) {
    case 1: { volatile uint32_t a = 0x20000001; (void)REG(a); } break;         /* 未對齊 */
    case 2: case 9: (void)REG(0x60000000); break; /* 無效位址 */
    case 3: __asm volatile("udf #0"); break;
    case 4: ((void (*)(void))0x08000100)(); break;/* Thumb 位元為 0 */
    case 5: __asm volatile("cpsid i; svc 0"); break;
    case 6: REG(0x08000000) = 0; break;           /* Flash 未解鎖 */
    case 7: IWDG_KR = 0xCCCC; IWDG_KR = 0x5555; IWDG_PR = 0; IWDG_RLR = 99; IWDG_KR = 0xAAAA; for (;;) {}
    case 8: SCB_AIRCR = 0x05FA0004; for (;;) {}
    }
    for (;;) __asm volatile("bkpt 3");
}
