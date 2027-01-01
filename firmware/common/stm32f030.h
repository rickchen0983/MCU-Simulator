/* 示範與測試韌體用的最小暫存器定義。你自己的專案請照常使用 CMSIS / HAL / LL。 */
#pragma once
#include <stdint.h>
#define REG(a) (*(volatile uint32_t *)(a))

#define RCC_CR       REG(0x40021000)
#define RCC_CFGR     REG(0x40021004)
#define RCC_AHBENR   REG(0x40021014)
#define RCC_APB2ENR  REG(0x40021018)
#define RCC_APB1ENR  REG(0x4002101C)
#define RCC_CSR      REG(0x40021024)
#define FLASH_ACR    REG(0x40022000)
#define FLASH_KEYR   REG(0x40022004)
#define FLASH_SR     REG(0x4002200C)
#define FLASH_CR     REG(0x40022010)
#define FLASH_AR     REG(0x40022014)

typedef struct { volatile uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR, AFR[2], BRR; } GPIO_t;
#define GPIOA ((GPIO_t *)0x48000000)
#define GPIOB ((GPIO_t *)0x48000400)
#define GPIOC ((GPIO_t *)0x48000800)

typedef struct { volatile uint32_t CR1, CR2, CR3, BRR, GTPR, RTOR, RQR, ISR, ICR, RDR, TDR; } USART_t;
#define USART1 ((USART_t *)0x40013800)
#define USART2 ((USART_t *)0x40004400)

typedef struct { volatile uint32_t CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR, RCR, CCR1, CCR2, CCR3, CCR4, BDTR; } TIM_t;
#define TIM3  ((TIM_t *)0x40000400)
#define TIM6  ((TIM_t *)0x40001000)
#define TIM14 ((TIM_t *)0x40002000)

#define SYSCFG_EXTICR(n) REG(0x40010008 + 4 * (n))
#define EXTI_IMR     REG(0x40010400)
#define EXTI_RTSR    REG(0x40010408)
#define EXTI_FTSR    REG(0x4001040C)
#define EXTI_PR      REG(0x40010414)
#define ADC_ISR      REG(0x40012400)
#define ADC_CR       REG(0x40012408)
#define ADC_SMPR     REG(0x40012414)
#define ADC_CHSELR   REG(0x40012428)
#define ADC_DR       REG(0x40012440)
#define IWDG_KR      REG(0x40003000)
#define IWDG_PR      REG(0x40003004)
#define IWDG_RLR     REG(0x40003008)

#define SYST_CSR     REG(0xE000E010)
#define SYST_RVR     REG(0xE000E014)
#define SYST_CVR     REG(0xE000E018)
#define NVIC_ISER    REG(0xE000E100)
#define NVIC_ISPR    REG(0xE000E200)
#define NVIC_IPR(n)  REG(0xE000E400 + 4 * (n))
#define SCB_ICSR     REG(0xE000ED04)
#define SCB_AIRCR    REG(0xE000ED0C)
#define SCB_SHPR3    REG(0xE000ED20)
