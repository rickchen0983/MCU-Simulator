/* STM32L476G-DISCO 示範:HSI16 → PLL 80 MHz
 *   玻璃 LCD 捲動文字(由序列埠輸入可更換)、LD5 (PE8) 1 kHz PWM 呼吸燈、LD4 (PB2) 閃爍
 *   搖桿:上/下改變閃爍速度,左/右改變捲動方向,中鍵恢復預設文字
 *   USART2 (PD5/PD6) 115200 每 500 ms 回報;SPI2 每 100 ms 讀取陀螺儀 (CS = PD7) */
#include "board.h"
#include "common/glassfont.h"
#define RCC 0x40021000u
#define USART2 0x40004400u
#define SPI2 0x40003800u
#define TIM1 0x40012C00u
#define LCD 0x40002400u

static void clock(void)
{
    REG(RCC) |= 1 << 8;
    while (!(REG(RCC) >> 10 & 1))
    {
    }
    REG(0x40022000) = (REG(0x40022000) & ~7u) | 4;
    while ((REG(0x40022000) & 7) != 4)
    {
    }
    REG(RCC + 0x0C) = 2 | 10 << 8 | 1 << 24;
    REG(RCC) |= 1 << 24;
    while (!(REG(RCC) >> 25 & 1))
    {
    }
    REG(RCC + 8) |= 3;
    while ((REG(RCC + 8) >> 2 & 3) != 3)
    {
    }
}

static uint8_t spi(uint8_t v)
{
    while (!(REG(SPI2 + 8) & 2))
    {
    }
    *(volatile uint8_t *)(SPI2 + 12) = v;
    while (!(REG(SPI2 + 8) & 1))
    {
    }
    return *(volatile uint8_t *)(SPI2 + 12);
}

static uint8_t gyro(uint8_t reg)
{
    put('D', 7, 0);
    spi(0x80 | reg);
    uint8_t v = spi(0);
    while (REG(SPI2 + 8) >> 7 & 1)
    {
    }
    put('D', 7, 1);
    return v;
}

/* 每位的 E/D/P/N、M/C/COL/DP、B/A/K/J、G/F/Q/H 所接的段 */
static const uint8_t seg[6][4] = {{4, 23, 22, 3},   {6, 13, 12, 5},   {15, 29, 28, 14},
                                  {31, 33, 32, 30}, {35, 25, 24, 34}, {17, 8, 9, 26}};

static void show(const char *t, int len, int pos)
{
    uint32_t ram[8] = {0};
    for (int d = 0; d < 6; d++)
    {
        uint16_t c = glass(t[((pos + d) % len + len) % len]);
        for (int com = 0; com < 4; com++)
        {
            for (int b = 0; b < 4; b++)
            {
                if (c >> ((3 - com) * 4 + b) & 1)
                {
                    ram[com * 2 + seg[d][b] / 32] |= 1u << seg[d][b] % 32;
                }
            }
        }
    }
    while (REG(LCD + 8) & 4)
    {
    }
    for (int i = 0; i < 8; i++)
    {
        REG(LCD + 0x14 + i * 4) = ram[i];
    }
    REG(LCD + 8) = 4;
}

void IRQ_Dispatch(void)
{
    uartIrq(USART2);
}

int main(void)
{
    clock();
    REG(RCC + 0x4C) |= 0x1F;                                 /* GPIOA~E */
    REG(RCC + 0x58) |= 1 << 9 | 1 << 14 | 1 << 17 | 1 << 28; /* LCD、SPI2、USART2、PWR */
    REG(RCC + 0x60) |= 1 << 11;
    (void)REG(RCC + 0x60); /* TIM1 */
    systick(80000000);
    pin('B', 2, OUT, 0, 0);
    pin('E', 8, AF, 1, 0);
    pin('A', 0, IN, 0, PULLDOWN);
    pin('A', 1, IN, 0, PULLDOWN);
    pin('A', 2, IN, 0, PULLDOWN);
    pin('A', 3, IN, 0, PULLDOWN);
    pin('A', 5, IN, 0, PULLDOWN);
    pin('D', 5, AF, 7, 0);
    pin('D', 6, AF, 7, PULLUP);
    uartInit(USART2, 80000000, 115200);
    uartIrqOn(USART2, 38);
    put('D', 7, 1);
    pin('D', 7, OUT, 0, 0);
    put('E', 0, 1);
    pin('E', 0, OUT, 0, 0);
    put('C', 0, 1);
    pin('C', 0, OUT, 0, 0);
    pin('D', 1, AF, 5, 0);
    pin('D', 3, AF, 5, 0);
    pin('D', 4, AF, 5, 0);
    REG(SPI2 + 4) = 7 << 8 | 1 << 12;
    REG(SPI2) = 1 << 2 | 3 << 3 | 3 << 8 | 1 << 6; /* 8 位元、主模式、/16 = 5 MHz */
    REG(TIM1 + 0x28) = 79;
    REG(TIM1 + 0x2C) = 999;
    REG(TIM1 + 0x18) = 6 << 4 | 8;
    REG(TIM1 + 0x20) = 4;
    REG(TIM1 + 0x44) = 1 << 15;
    REG(TIM1 + 0x14) = 1;
    REG(TIM1) = 0x81;
    /* LCD:LSI 供應時脈 */
    REG(RCC + 0x94) |= 1;
    while (!(REG(RCC + 0x94) & 2))
    {
    }
    REG(0x40007000) |= 1 << 8;
    while (!(REG(0x40007000) >> 8 & 1))
    {
    }
    REG(RCC + 0x90) |= 2 << 8 | 1 << 15;
    static const char *const pins[] = {"A\6\7\10\11\12\17", "B\1\4\5\11\14\15\16\17", "C\3\4\5\6\7\10",
                                       "D\10\11\12\13\14\15\16\17"};
    for (int i = 0; i < 4; i++)
    {
        for (const char *p = pins[i] + 1; *p; p++)
        {
            pin(pins[i][0], *p, AF, 11, 0);
        }
    }
    pin('B', 0, AF, 11, 0);
    REG(LCD + 4) = 4 << 4 | 5 << 10 | 15 << 18;
    while (!(REG(LCD + 8) >> 5 & 1))
    {
    }
    REG(LCD) = 2 << 5 | 3 << 2;
    REG(LCD) |= 1;
    while (!(REG(LCD + 8) >> 4 & 1))
    {
    }

    static const char def[] = "STM32L476 DISCOVERY   ";
    static char text[40];
    int len = 0;
    for (; def[len]; len++)
    {
        text[len] = def[len];
    }
    char line[80], *o = str(line, "\r\nSTM32L476G-DISCO demo\r\nGYRO WHO_AM_I=");
    o = num(o, gyro(0x0F));
    str(o, "\r\n");
    uartPut(USART2, line);
    gyro(0x0F);
    uint32_t tl = 0, ts = 0, tu = 0, tg = 0, period = 250;
    int pos = 0, dir = 1, led = 0, x = 0, held = 0, edit = 0;
    for (;;)
    {
        __asm volatile("wfi");
        const uint32_t t = ms;
        if (t - tl >= period)
        {
            tl += period;
            put('B', 2, led ^= 1);
        }
        if (t - ts >= 300)
        {
            ts += 300;
            show(text, len, pos);
            pos += dir;
        }
        if (t - tg >= 100)
        {
            tg += 100;
            x = (int16_t)(gyro(0x28) | gyro(0x29) << 8);
        }
        REG(TIM1 + 0x34) = t % 2000 < 1000 ? t % 1000 : 999 - t % 1000;
        const int k = get('A', 0) | get('A', 1) << 1 | get('A', 2) << 2 | get('A', 3) << 3 | get('A', 5) << 4;
        if (k != held && k)
        {
            if (k & 1)
            {
                for (len = 0; def[len]; len++)
                {
                    text[len] = def[len];
                }
                pos = 0;
            }
            if (k & 2)
            {
                dir = -1;
            }
            if (k & 4)
            {
                dir = 1;
            }
            if (k & 8 && period > 50)
            {
                period /= 2;
            }
            if (k & 16 && period < 1000)
            {
                period *= 2;
            }
        }
        held = k;
        for (int c; (c = uartGet()) >= 0;)
        {
            if (!edit)
            {
                len = 0;
                edit = 1;
            }
            if (c == '\r' || c == '\n')
            {
                while (len < 6 || text[len - 1] != ' ')
                {
                    text[len++] = ' ';
                }
                edit = 0;
                pos = 0;
            }
            else if (len < 32)
            {
                text[len++] = (char)c;
            }
        }
        if (t - tu >= 500)
        {
            tu += 500;
            o = str(line, "t=");
            o = num(o, (int)t);
            o = str(o, " led=");
            o = num(o, (int)period);
            o = str(o, " gyroX=");
            o = num(o, x);
            str(o, "\r\n");
            uartPut(USART2, line);
        }
    }
}
