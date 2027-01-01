/* 示範程式共用:暫存器存取與腳位設定(L4 與 F7 的 GPIO、USART、SysTick 配置相同)。 */
#pragma once
#include <stdint.h>

/* 存取位址 a 的 32 位元暫存器,可讀可寫,例如 REG(0x400168AC) = 5;
 * volatile:內容可能被硬體改變,編譯器每次都要真的去讀寫 */
#define REG(a) (*(volatile uint32_t *)(a))

#if defined(STM32L476)
#define GPIO(p) (0x48000000u + ((p) - 'A') * 0x400u)
#elif defined(STM32F746)
#define GPIO(p) (0x40020000u + ((p) - 'A') * 0x400u)
#endif
enum
{
    IN,
    OUT,
    AF,
    ANALOG
};

enum
{
    PUSHPULL = 0,
    OPENDRAIN = 1,
    PULLUP = 2,
    PULLDOWN = 4
};

static inline void pin(char p, int n, int mode, int af, int opt)
{
    const uint32_t g = GPIO(p);
    REG(g + 0x08) |= 3u << n * 2;
    REG(g + 0x04) = (REG(g + 0x04) & ~(1u << n)) | (uint32_t)(opt & 1) << n;
    REG(g + 0x0C) = (REG(g + 0x0C) & ~(3u << n * 2)) | (uint32_t)(opt >> 1 & 3) << n * 2;
    REG(g + 0x20 + n / 8 * 4) = (REG(g + 0x20 + n / 8 * 4) & ~(15u << n % 8 * 4)) | (uint32_t)af << n % 8 * 4;
    REG(g + 0x00) = (REG(g + 0x00) & ~(3u << n * 2)) | (uint32_t)mode << n * 2;
}

static inline void put(char p, int n, int v)
{
    REG(GPIO(p) + 0x18) = v ? 1u << n : 1u << (n + 16);
}

static inline int get(char p, int n)
{
    return REG(GPIO(p) + 0x10) >> n & 1;
}

static volatile uint32_t ms;

void SysTick_Handler(void)
{
    ms++;
}

static inline void systick(uint32_t hz)
{
    REG(0xE000E014) = hz / 1000 - 1;
    REG(0xE000E018) = 0;
    REG(0xE000E010) = 7;
}

static inline void uartInit(uint32_t u, uint32_t clk, uint32_t baud)
{
    REG(u + 0x0C) = (clk + baud / 2) / baud;
    REG(u) = 0xD;
}

static inline void uartPut(uint32_t u, const char *s)
{
    for (; *s; s++)
    {
        while (!(REG(u + 0x1C) >> 7 & 1))
        {
        }
        REG(u + 0x28) = (uint8_t)*s;
    }
}

/* 中斷接收:在 IRQ_Dispatch 中呼叫 uartIrq,主程式以 uartGet 取出(沒有資料時為 -1) */
static volatile uint8_t rxBuf[64];
static volatile uint32_t rxHead, rxTail;

static inline void uartIrqOn(uint32_t u, int irq)
{
    REG(u) |= 1 << 5;
    REG(0xE000E100 + irq / 32 * 4) = 1u << irq % 32;
}

static inline void uartIrq(uint32_t u)
{
    if (REG(u + 0x1C) & 8)
    {
        REG(u + 0x20) = 8;
    }
    if (REG(u + 0x1C) >> 5 & 1)
    {
        rxBuf[rxHead % 64] = (uint8_t)REG(u + 0x24);
        rxHead++;
    }
}

static inline int uartGet(void)
{
    return rxTail == rxHead ? -1 : rxBuf[rxTail++ % 64];
}

static inline char *num(char *o, int v)
{
    char t[12];
    int n = 0;
    if (v < 0)
    {
        *o++ = '-';
        v = -v;
    }
    do
    {
        t[n++] = (char)('0' + v % 10);
    } while (v /= 10);
    while (n)
    {
        *o++ = t[--n];
    }
    *o = 0;
    return o;
}

static inline char *str(char *o, const char *s)
{
    while (*s)
    {
        *o++ = *s++;
    }
    *o = 0;
    return o;
}
