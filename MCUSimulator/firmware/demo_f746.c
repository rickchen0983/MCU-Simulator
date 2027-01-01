/* STM32F746G-DISCO 示範:HSE 25 MHz → PLL 216 MHz
 *   480x272 螢幕小畫家:觸控畫線、右側選色、藍色按鍵清除;下方長條為 A0 (PA0) 類比電壓
 *   LD1 (PI1 / D13) 閃爍、D3 (PB4) 1 kHz PWM、USART1 (PA9/PB7) 115200 每 500 ms 回報 */
#include "board.h"
#define RCC 0x40023800u
#define USART1 0x40011000u
#define TIM3 0x40000400u
#define I2C3 0x40005C00u
#define LTDC 0x40016800u
#define ADC3 0x40012200u
#define W 480
#define H 272
static uint8_t fb[W * H] __attribute__((aligned(64)));
static const uint32_t palette[8] = {0x101820, 0xFFFFFF, 0xE53935, 0xFDD835, 0x43A047, 0x1E88E5, 0x8E24AA, 0x37474F};
static const uint8_t font[][5] = {        /* 5x7,0x20 起 */
{0,0,0,0,0},{0,0,95,0,0},{0,7,0,7,0},{20,127,20,127,20},{36,42,127,42,18},{35,19,8,100,98},{54,73,85,34,80},{0,5,3,0,0},{0,28,34,65,0},{0,65,34,28,0},{20,8,62,8,20},{8,8,62,8,8},{0,80,48,0,0},{8,8,8,8,8},{0,96,96,0,0},{32,16,8,4,2},
{62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},{0,54,54,0,0},{0,86,54,0,0},{8,20,34,65,0},{20,20,20,20,20},{0,65,34,20,8},{2,1,81,9,6},
{50,73,121,65,62},{126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},
{127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},{1,1,127,1,1},{63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},{7,8,112,8,7},{97,81,73,69,67}};
static void fill(int x, int y, int w, int h, int c) { for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) if (i >= 0 && j >= 0 && i < W && j < H) fb[j * W + i] = (uint8_t)c; }
static void text(int x, int y, const char *s, int fg, int bg) { for (; *s; s++, x += 12) for (int i = 0; i < 6; i++) for (int j = 0; j < 8; j++) fill(x + i * 2, y + j * 2, 2, 2, i < 5 && *s >= 32 && *s < 91 && font[*s - 32][i] >> j & 1 ? fg : bg); }
static void clock(void) {
    REG(RCC + 0x40) |= 1 << 28; (void)REG(RCC + 0x40);
    REG(RCC) |= 1 << 16; while (!(REG(RCC) >> 17 & 1)) {}
    REG(RCC + 4) = 25 | 432 << 6 | 0 << 16 | 1 << 22 | 9 << 24;
    REG(RCC) |= 1 << 24; while (!(REG(RCC) >> 25 & 1)) {}
    REG(0x40007000) |= 1 << 16; while (!(REG(0x40007004) >> 16 & 1)) {}         /* over-drive */
    REG(0x40007000) |= 1 << 17; while (!(REG(0x40007004) >> 17 & 1)) {}
    REG(0x40023C00) = 7 | 1 << 8 | 1 << 9; while ((REG(0x40023C00) & 15) != 7) {}
    REG(RCC + 8) = 5 << 10 | 4 << 13; REG(RCC + 8) |= 2; while ((REG(RCC + 8) >> 2 & 3) != 2) {}
    REG(RCC + 0x88) = 192 << 6 | 1 << 16 | 4 << 24 | 5 << 28; REG(RCC + 0x8C) = 1 << 16;  /* LCD 9.6 MHz */
    REG(RCC) |= 1 << 28; while (!(REG(RCC) >> 29 & 1)) {}
}
static void lcd(void) {
    static const struct { char p; uint8_t af; uint16_t m; } l[] = {{'E', 14, 1 << 4}, {'G', 9, 1 << 12}, {'I', 14, 0xC600}, {'J', 14, 0xEFFF}, {'K', 14, 0xF7}};
    for (int i = 0; i < 5; i++) for (int n = 0; n < 16; n++) if (l[i].m >> n & 1) pin(l[i].p, n, AF, l[i].af, 0);
    pin('I', 12, OUT, 0, 0); pin('K', 3, OUT, 0, 0); put('I', 12, 1); put('K', 3, 1);
    REG(LTDC + 0x08) = 40 << 16 | 9; REG(LTDC + 0x0C) = 53 << 16 | 11; REG(LTDC + 0x10) = 533 << 16 | 283; REG(LTDC + 0x14) = 565 << 16 | 285;
    REG(LTDC + 0x88) = 533 << 16 | 54; REG(LTDC + 0x8C) = 283 << 16 | 12; REG(LTDC + 0x94) = 5; REG(LTDC + 0x98) = 255; REG(LTDC + 0xA0) = 4 << 8 | 5;
    REG(LTDC + 0xAC) = (uint32_t)fb; REG(LTDC + 0xB0) = W << 16 | (W + 3); REG(LTDC + 0xB4) = H;
    for (uint32_t i = 0; i < 8; i++) REG(LTDC + 0xC4) = i << 24 | palette[i];
    REG(LTDC + 0x84) = 1 | 1 << 4; REG(LTDC + 0x24) = 1; REG(LTDC + 0x18) |= 1;
}
static int i2cRead(uint8_t reg, uint8_t *d, int n) {
    REG(I2C3 + 0x1C) = 0x38;
    REG(I2C3 + 4) = 0x70 | 1 << 16 | 1 << 13; while (!(REG(I2C3 + 0x18) & 0x12)) {}
    if (REG(I2C3 + 0x18) & 0x10) { REG(I2C3 + 0x1C) = 0x30; return 0; }
    REG(I2C3 + 0x28) = reg; while (!(REG(I2C3 + 0x18) >> 6 & 1)) {}
    REG(I2C3 + 4) = 0x70 | 1 << 10 | (uint32_t)n << 16 | 1 << 25 | 1 << 13;
    while (n--) { while (!(REG(I2C3 + 0x18) >> 2 & 1)) {} *d++ = (uint8_t)REG(I2C3 + 0x24); }
    while (!(REG(I2C3 + 0x18) >> 5 & 1)) {}
    return 1;
}
static void screen(void) {
    fill(0, 0, W, H, 0); fill(0, 0, W, 24, 5); text(8, 4, "STM32F746G-DISCO  TOUCH TO DRAW", 1, 5);
    for (int i = 0; i < 6; i++) fill(440, 28 + i * 36, 36, 32, i + 1);
    fill(0, 248, W, 24, 7);
}
int main(void) {
    clock();
    REG(RCC + 0x30) |= 0x7FF; REG(RCC + 0x40) |= 1 << 1 | 1 << 23; REG(RCC + 0x44) |= 1 << 4 | 1 << 10 | 1 << 26; (void)REG(RCC + 0x44);
    systick(216000000);
    pin('I', 1, OUT, 0, 0); pin('I', 11, IN, 0, 0); pin('I', 13, IN, 0, 0);
    pin('A', 9, AF, 7, 0); pin('B', 7, AF, 7, PULLUP); uartInit(USART1, 108000000, 115200);
    pin('H', 7, AF, 4, OPENDRAIN); pin('H', 8, AF, 4, OPENDRAIN); REG(I2C3 + 0x10) = 0x40912732; REG(I2C3) = 1;
    pin('B', 4, AF, 2, 0); REG(TIM3 + 0x28) = 107; REG(TIM3 + 0x2C) = 999; REG(TIM3 + 0x18) = 6 << 4 | 8; REG(TIM3 + 0x20) = 1; REG(TIM3 + 0x14) = 1; REG(TIM3) = 0x81;
    pin('A', 0, ANALOG, 0, 0); REG(0x40012304) = 1 << 16; REG(ADC3 + 0x10) = 7; REG(ADC3 + 8) = 1;
    screen(); lcd();
    char line[80], *o; uint8_t id = 0; i2cRead(0xA8, &id, 1);
    o = str(line, "\r\nSTM32F746G-DISCO demo\r\nTOUCH ID="); o = num(o, id); str(o, "\r\n"); uartPut(USART1, line);
    uint32_t tl = 0, tu = 0, tt = 0; int led = 0, colour = 3, x = -1, y = -1, adc = 0;
    for (;;) {
        __asm volatile("wfi");
        const uint32_t t = ms;
        if (t - tl >= 250) { tl += 250; put('I', 1, led ^= 1); }
        REG(TIM3 + 0x34) = t % 2000 < 1000 ? t % 1000 : 999 - t % 1000;
        if (get('I', 11)) { screen(); x = -1; }
        if (t - tt >= 10) {
            tt += 10; uint8_t d[5];
            if (i2cRead(2, d, 5) && (d[0] & 15)) {
                const int ny = (d[1] & 15) << 8 | d[2], nx = (d[3] & 15) << 8 | d[4];        /* FT5336 的 X/Y 與螢幕相反 */
                if (nx >= 440) { const int i = (ny - 28) / 36; if (ny >= 28 && i < 6) colour = i + 1; x = -1; }
                else if (ny > 26 && ny < 246) {
                    if (x < 0) { x = nx; y = ny; }
                    const int dx = nx - x, dy = ny - y, n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
                    for (int i = 0; i <= n; i++) { const int px = x + (n ? dx * i / n : 0), py = y + (n ? dy * i / n : 0); if (py > 26 && py < 245) fill(px - 1, py - 1, px < 438 ? 4 : 2, 4, colour); }
                    x = nx; y = ny;
                }
            } else x = -1;
        }
        if (t - tu >= 500) {
            tu += 500; REG(ADC3 + 8) |= 1 << 30; while (!(REG(ADC3) >> 1 & 1)) {} adc = (int)REG(ADC3 + 0x4C);
            o = str(line, "A0="); o = num(o, adc); str(o, "    "); text(8, 252, line, 1, 7); fill(120, 254, 300, 12, 0); fill(120, 254, adc * 300 / 4095, 12, 4);
            o = str(line, "t="); o = num(o, (int)t); o = str(o, " adc="); o = num(o, adc); o = str(o, " touch="); o = num(o, x); o = str(o, ","); o = num(o, y); str(o, "\r\n"); uartPut(USART1, line);
        }
    }
}
