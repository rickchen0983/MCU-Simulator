/*
 * 示範韌體 (Nucleo-F030R8 腳位)
 *   SysTick  1 ms 時基,PA5 (LD2) 閃爍
 *   PC13     使用者按鍵,EXTI 中斷切換閃爍速度
 *   USART2   115200 8N1,RXNE 中斷;輸入 h 看指令
 *   TIM3_CH1 PA6 PWM 呼吸燈
 *   ADC      通道 0 (PA0)
 */
#include "stm32f030.h"

static volatile uint32_t ms;
static volatile uint32_t period = 500;
static volatile char rx[64];
static volatile uint8_t rx_head, rx_tail;

void SysTick_Handler(void) { ms++; }

void EXTI4_15_IRQHandler(void) {
    if (EXTI_PR & (1u << 13)) {
        EXTI_PR = 1u << 13;
        period = period == 500 ? 100 : 500;
    }
}
void USART2_IRQHandler(void) {
    if (USART2->ISR & (1u << 5)) {
        rx[rx_head & 63] = (char)USART2->RDR;
        rx_head++;
    }
}

static void put_char(char c) {
    while (!(USART2->ISR & (1u << 7))) {}
    USART2->TDR = (uint8_t)c;
}
static void put_str(const char *s) { while (*s) put_char(*s++); }
static void put_dec(uint32_t v) {
    char b[11];
    int i = 10;
    b[10] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    put_str(b + i);
}

static void clock_48mhz(void) {
    FLASH_ACR = 0x11;                                  /* 1 wait state + prefetch */
    RCC_CFGR = 10u << 18;                              /* HSI/2 * 12 = 48 MHz */
    RCC_CR |= 1u << 24;
    while (!(RCC_CR & (1u << 25))) {}
    RCC_CFGR |= 2;
    while ((RCC_CFGR & 0xC) != 0x8) {}
}

static uint32_t adc_read(void) {
    ADC_CHSELR = 1;
    ADC_CR |= 1u << 2;
    while (!(ADC_ISR & (1u << 2))) {}
    return ADC_DR;
}

static void command(char c) {
    switch (c) {
    case 'h': put_str("h:help  t:uptime  a:read ADC  f:toggle blink rate  x:crash (HardFault)\r\n"); break;
    case 't': put_str("uptime "); put_dec(ms); put_str(" ms\r\n"); break;
    case 'a': put_str("PA0 = "); put_dec(adc_read() * 3300 / 4095); put_str(" mV\r\n"); break;
    case 'f': period = period == 500 ? 100 : 500; put_str("period "); put_dec(period); put_str(" ms\r\n"); break;
    case 'x': put_str("reading 0x60000000 ...\r\n"); while (!(USART2->ISR & (1u << 6))) {} (void)REG(0x60000000); break;
    case '\r': case '\n': break;
    default: put_str("? "); put_char(c); put_str("\r\n");
    }
}

int main(void) {
    clock_48mhz();
    RCC_AHBENR |= (1u << 17) | (1u << 19);
    RCC_APB1ENR |= (1u << 17) | (1u << 1);
    RCC_APB2ENR |= (1u << 0) | (1u << 9);

    /* PA0 類比, PA2/PA3 AF1 (USART2), PA5 輸出, PA6 AF1 (TIM3_CH1) */
    GPIOA->AFR[0] = (1u << 8) | (1u << 12) | (1u << 24);
    GPIOA->MODER |= 3u | (2u << 4) | (2u << 6) | (1u << 10) | (2u << 12);

    SYSCFG_EXTICR(3) = 2u << 4;                        /* EXTI13 <- PC13 */
    EXTI_FTSR |= 1u << 13;
    EXTI_IMR |= 1u << 13;

    USART2->BRR = 48000000 / 115200;
    USART2->CR1 = (1u << 5) | (1u << 3) | (1u << 2) | 1u;

    TIM3->PSC = 47;                                    /* 1 MHz */
    TIM3->ARR = 999;                                   /* 1 kHz PWM */
    TIM3->CCMR1 = (6u << 4) | (1u << 3);
    TIM3->CCER = 1;
    TIM3->CR1 = 1;

    ADC_CR = 1u << 31;
    while (ADC_CR & (1u << 31)) {}
    ADC_CR = 1;
    while (!(ADC_ISR & 1)) {}

    NVIC_ISER = (1u << 7) | (1u << 28);
    SYST_RVR = 48000 - 1;
    SYST_CVR = 0;
    SYST_CSR = 7;

    put_str("\r\nSTM32F030R8 demo @ 48 MHz\r\n");
    command('h');

    uint32_t last_led = 0, last_pwm = 0;
    int duty = 0, dir = 10;
    for (;;) {
        uint32_t now = ms;
        if (now - last_led >= period) { last_led = now; GPIOA->ODR ^= 1u << 5; }
        if (now - last_pwm >= 10) {
            last_pwm = now;
            duty += dir;
            if (duty <= 0 || duty >= 1000) dir = -dir;
            TIM3->CCR1 = (uint32_t)duty;
        }
        while (rx_tail != rx_head) command(rx[rx_tail++ & 63]);
        __asm volatile("wfi");
    }
}
