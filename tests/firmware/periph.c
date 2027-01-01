/* 周邊與例外行為測試。結果寫入 results[],由 run_tests.py 依符號讀取並核對。 */
#include "stm32f030.h"
enum { R_SYSTICK_N, R_SYSTICK_IPSR, R_NEST, R_TAIL, R_PRIMASK, R_TIM, R_TIMCNT, R_SVC, R_SWITCH, R_ADC, R_FLASH, R_BYTE, R_TIMPOLL, R_GATED, R_WFI_MASK, R_EXTI, R_LOOPCYC, R_TX, R_DONE, R_MAX = 24 };
volatile uint32_t results[R_MAX];
volatile uint32_t ticks, trace, tim6n, svc_arg, exti_n;
uint32_t *volatile task_sp[2];
volatile uint32_t cur, count[2];
static uint32_t stk[2][64] __attribute__((aligned(8)));
#define IPSR() ({ uint32_t x; __asm volatile("mrs %0, ipsr" : "=r"(x)); x; })

void SysTick_Handler(void) { ticks++; results[R_SYSTICK_IPSR] = IPSR(); }
/* 低優先權 TIM3 處理中觸發高優先權 TIM14,應立即搶占;同級 TIM6 則須等待 */
void TIM3_IRQHandler(void)  { trace = trace * 16 + 1; NVIC_ISPR = 1u << 17; NVIC_ISPR = 1u << 19; __asm volatile("dsb; isb"); trace = trace * 16 + 2; }
void TIM14_IRQHandler(void) { trace = trace * 16 + 3; }
void TIM6_IRQHandler(void)  { if (TIM6->SR & 1) { TIM6->SR = 0; tim6n++; } else trace = trace * 16 + 4; }
void EXTI0_1_IRQHandler(void) { EXTI_PR = 1; exti_n++; }
__attribute__((naked)) void SVC_Handler(void) {
    __asm volatile("mov r0, sp\n ldr r1, [r0, #24]\n sub r1, #2\n ldrb r1, [r1]\n ldr r2, =svc_arg\n str r1, [r2]\n ldr r1, [r0]\n add r1, #1\n str r1, [r0]\n bx lr\n .ltorg");
}
uint32_t *switch_sp(uint32_t *sp) { task_sp[cur] = sp; cur ^= 1; return task_sp[cur]; }
__attribute__((naked)) void PendSV_Handler(void) {
    __asm volatile("mrs r0, psp\n sub r0, #32\n mov r1, r0\n stmia r1!, {r4-r7}\n mov r4, r8\n mov r5, r9\n mov r6, r10\n mov r7, r11\n stmia r1!, {r4-r7}\n"
        "push {r0, lr}\n add sp, #4\n sub sp, #4\n bl switch_sp\n mov r1, r0\n add r1, #16\n ldmia r1!, {r4-r7}\n mov r8, r4\n mov r9, r5\n mov r10, r6\n mov r11, r7\n"
        "msr psp, r1\n ldmia r0!, {r4-r7}\n pop {r1, pc}\n");
}
#define YIELD() do { SCB_ICSR = 1u << 28; __asm volatile("dsb; isb"); } while (0)
static void finish(void);
static void task0(void) { for (int i = 0; i < 10; i++) { count[0]++; YIELD(); } results[R_SWITCH] = count[0] * 100 + count[1]; finish(); }
static void task1(void) { for (;;) { count[1]++; YIELD(); } }

static void finish(void) { results[R_DONE] = 0xD01E; for (;;) __asm volatile("bkpt 1"); }

int main(void) {
    /* SysTick:每 1000 週期一次 */
    SYST_RVR = 999; SYST_CVR = 0; SYST_CSR = 7;
    while (ticks < 10) __asm volatile("wfi");
    SYST_CSR = 0; results[R_SYSTICK_N] = ticks;

    /* 固定迴圈的週期數:SUBS(1) + BNE(3) = 每圈 4 */
    SYST_RVR = 0xFFFFFF; SYST_CVR = 0; SYST_CSR = 5;
    { uint32_t a, b, n = 100; __asm volatile(".align 2\n ldr %0, [%3]\n 1: sub %2, #1\n bne 1b\n ldr %1, [%3]" : "=&l"(a), "=&l"(b), "+l"(n) : "l"(&SYST_CVR) : "cc"); results[R_LOOPCYC] = a - b; }
    SYST_CSR = 0;

    /* 巢狀中斷 */
    NVIC_IPR(4) = 0x000080C0 & 0xFFFF; NVIC_IPR(4) = (0x80u << 0) | (0x80u << 8) | (0x40u << 24);
    NVIC_ISER = (1u << 16) | (1u << 17) | (1u << 19);
    trace = 0; NVIC_ISPR = 1u << 16; __asm volatile("dsb; isb");
    results[R_NEST] = trace;

    /* PRIMASK 擋住中斷,但 WFI 仍會被喚醒 */
    __asm volatile("cpsid i"); trace = 0; NVIC_ISPR = 1u << 19; __asm volatile("wfi"); results[R_WFI_MASK] = trace + 1;
    __asm volatile("cpsie i; isb"); results[R_PRIMASK] = trace;

    /* 時脈未開的周邊:寫入無效 */
    TIM6->ARR = 1234; results[R_GATED] = TIM6->ARR;
    RCC_APB1ENR |= (1u << 4) | (1u << 1); RCC_AHBENR |= 1u << 17; RCC_APB2ENR |= 1u | (1u << 9) | (1u << 14);

    /* TIM6:PSC=7 → 1 MHz,ARR=99 → 每 100 us;同時用 SysTick 量 20 次中斷的長度 */
    TIM6->PSC = 7; TIM6->ARR = 99; TIM6->EGR = 1; TIM6->SR = 0; TIM6->DIER = 1;
    SYST_RVR = 0xFFFFFF; SYST_CVR = 0; SYST_CSR = 5; TIM6->CR1 = 1;
    while (tim6n < 20) __asm volatile("wfi");
    results[R_TIM] = 0x1000000 - SYST_CVR; SYST_CSR = 0; TIM6->CR1 = 0; results[R_TIMCNT] = tim6n;

    /* 輪詢 TIM3 CC2 旗標 */
    TIM3->PSC = 0; TIM3->ARR = 4999; TIM3->CCR2 = 3000; TIM3->EGR = 1; TIM3->SR = 0; TIM3->CR1 = 1;
    while (!(TIM3->SR & 4)) {} { uint32_t c = TIM3->CNT; while (!(TIM3->SR & 1)) {} results[R_TIMPOLL] = (c >= 3000 && c < 3030) | (TIM3->CNT < 30) << 1; } TIM3->CR1 = 0;

    { register uint32_t r0 __asm("r0") = 41; __asm volatile("svc 7" : "+r"(r0)); results[R_SVC] = r0 * 256 + svc_arg; }

    /* ADC 通道 1 */
    GPIOA->MODER |= 0xC; ADC_CR = 1u << 31; while (ADC_CR >> 31) {} ADC_CR = 1; while (!(ADC_ISR & 1)) {}
    ADC_CHSELR = 2; ADC_CR |= 4; while (!(ADC_ISR & 4)) {} results[R_ADC] = ADC_DR;

    /* GPIO byte / halfword 寫入,以及輸出腳 PA0 觸發自己的 EXTI */
    GPIOA->MODER |= 1; *(volatile uint8_t *)((uint32_t)&GPIOA->ODR + 1) = 0x5A; *(volatile uint16_t *)&GPIOA->BSRR = 0x0003; results[R_BYTE] = GPIOA->ODR;
    EXTI_RTSR = 1; EXTI_IMR |= 1; NVIC_ISER = 1u << 5; GPIOA->BRR = 1; GPIOA->BSRR = 1; GPIOA->BRR = 1; GPIOA->BSRR = 1; __asm volatile("isb"); results[R_EXTI] = exti_n;

    /* Flash 抹寫 */
    FLASH_KEYR = 0x45670123; FLASH_KEYR = 0xCDEF89AB; FLASH_CR = 2; FLASH_AR = 0x0800FC00; FLASH_CR |= 0x40; while (FLASH_SR & 1) {}
    FLASH_CR = 1; *(volatile uint16_t *)0x0800FC00 = 0xCAFE; *(volatile uint16_t *)0x0800FC02 = 0x1234; FLASH_CR = 0x80; results[R_FLASH] = REG(0x0800FC00);

    /* USART1 9600 8N1 @ 8 MHz:兩個位元組需 2*10*833 週期 */
    GPIOA->AFR[1] = 0x110; GPIOA->MODER |= 2u << 18; USART1->BRR = 833; USART1->CR1 = 9;
    SYST_CVR = 0; SYST_CSR = 5; USART1->TDR = 'O'; while (!(USART1->ISR & 0x80)) {} USART1->TDR = 'K'; while (!(USART1->ISR & 0x40)) {}
    results[R_TX] = 0x1000000 - SYST_CVR; SYST_CSR = 0;

    /* PendSV + PSP 情境切換 */
    for (int i = 0; i < 2; i++) {
        uint32_t *s = &stk[i][64 - 16];
        s[8 + 6] = (uint32_t)(i ? task1 : task0) & ~1u; s[8 + 7] = 1u << 24; task_sp[i] = s;
    }
    SCB_SHPR3 = 0xC0u << 16;
    __asm volatile("msr psp, %0\n mov r0, #2\n msr control, r0\n isb" ::"r"(&stk[0][64]) : "r0");
    task0();
}
