/* STM32F746G-DISCO 示範:HSE 25 MHz → PLL 216 MHz
 *   480x272 螢幕小畫家:觸控畫線、右側選色、藍色按鍵清除;下方長條為 A0 (PA0) 類比電壓
 *   LD1 (PI1 / D13) 閃爍、D3 (PB4) 1 kHz PWM、USART1 (PA9/PB7) 115200 每 500 ms 回報 */
#include "board.h"

/* ---------------------------------------------------------------- 周邊位址與暫存器
 * 名稱與 ST 參考手冊 RM0385 相同 */
#define USART1 0x40011000u
#define GPIO_CLOCKS 0x7FFu                      /* GPIOA ~ GPIOK */

#define RCC 0x40023800u
#define RCC_CR         REG(RCC + 0x00)
#define RCC_PLLCFGR    REG(RCC + 0x04)
#define RCC_CFGR       REG(RCC + 0x08)
#define RCC_AHB1ENR    REG(RCC + 0x30)
#define RCC_APB1ENR    REG(RCC + 0x40)
#define RCC_APB2ENR    REG(RCC + 0x44)
#define RCC_PLLSAICFGR REG(RCC + 0x88)
#define RCC_DCKCFGR1   REG(RCC + 0x8C)

#define PWR_CR1   REG(0x40007000)
#define PWR_CSR1  REG(0x40007004)
#define FLASH_ACR REG(0x40023C00)

#define TIM3 0x40000400u
#define TIM3_CR1   REG(TIM3 + 0x00)
#define TIM3_EGR   REG(TIM3 + 0x14)
#define TIM3_CCMR1 REG(TIM3 + 0x18)
#define TIM3_CCER  REG(TIM3 + 0x20)
#define TIM3_PSC   REG(TIM3 + 0x28)
#define TIM3_ARR   REG(TIM3 + 0x2C)
#define TIM3_CCR1  REG(TIM3 + 0x34)

#define I2C3 0x40005C00u
#define I2C3_CR1     REG(I2C3 + 0x00)
#define I2C3_CR2     REG(I2C3 + 0x04)
#define I2C3_TIMINGR REG(I2C3 + 0x10)
#define I2C3_ISR     REG(I2C3 + 0x18)
#define I2C3_ICR     REG(I2C3 + 0x1C)
#define I2C3_RXDR    REG(I2C3 + 0x24)
#define I2C3_TXDR    REG(I2C3 + 0x28)

#define ADC3 0x40012200u
#define ADC3_SR    REG(ADC3 + 0x00)
#define ADC3_CR2   REG(ADC3 + 0x08)
#define ADC3_SMPR2 REG(ADC3 + 0x10)
#define ADC3_DR    REG(ADC3 + 0x4C)
#define ADC_CCR    REG(0x40012304)

#define LTDC 0x40016800u
/* LTDC 暫存器(名稱與 ST 參考手冊相同;L1 為第 1 圖層) */
#define LTDC_SSCR     REG(LTDC + 0x08)    /* 同步訊號寬度 */
#define LTDC_BPCR     REG(LTDC + 0x0C)    /* 後沿 */
#define LTDC_AWCR     REG(LTDC + 0x10)    /* 有效畫面 */
#define LTDC_TWCR     REG(LTDC + 0x14)    /* 一列與一張畫面的總長度 */
#define LTDC_GCR      REG(LTDC + 0x18)    /* 總開關 */
#define LTDC_SRCR     REG(LTDC + 0x24)    /* 讓圖層設定生效 */
#define LTDC_L1CR     REG(LTDC + 0x84)    /* 圖層開關 */
#define LTDC_L1WHPCR  REG(LTDC + 0x88)    /* 圖層水平範圍 */
#define LTDC_L1WVPCR  REG(LTDC + 0x8C)    /* 圖層垂直範圍 */
#define LTDC_L1PFCR   REG(LTDC + 0x94)    /* 像素格式 */
#define LTDC_L1CACR   REG(LTDC + 0x98)    /* 不透明度 */
#define LTDC_L1BFCR   REG(LTDC + 0xA0)    /* 混色方式 */
#define LTDC_L1CFBAR  REG(LTDC + 0xAC)    /* framebuffer 的位址 */
#define LTDC_L1CFBLR  REG(LTDC + 0xB0)    /* 一列的位元組數 */
#define LTDC_L1CFBLNR REG(LTDC + 0xB4)    /* 列數 */
#define LTDC_L1CLUTWR REG(LTDC + 0xC4)    /* 顏色表 */

/* ---------------------------------------------------------------- 畫面 */
#define W 480
#define H 272
#define TITLE_HEIGHT 24                         /* 上方標題列 */
#define STATUS_TOP 248                          /* 下方狀態列 */
#define PALETTE_LEFT 440                        /* 右側選色區 */
#define PALETTE_TOP 28
#define PALETTE_STEP 36
#define PALETTE_COUNT 6

enum { BLACK, WHITE, RED, YELLOW, GREEN, BLUE, PURPLE, GREY };

static const uint32_t palette[8] = {
    0x101820, 0xFFFFFF, 0xE53935, 0xFDD835, 0x43A047, 0x1E88E5, 0x8E24AA, 0x37474F,
};

/* 每個像素一個位元組(色號)。CPU 用 fill() 寫入,LTDC 硬體持續讀取並送到螢幕。
 * .framebuffer 在 stm32f746.ld 中固定放在 LTDC 讀得到的 SRAM,放錯位置會編譯失敗 */
static uint8_t fb[W * H] __attribute__((section(".framebuffer"), aligned(64)));

/* 5x7 點陣字,從 ASCII 0x20(空白)到 Z。
 * 每個數字是一直行,位元 0 在最上面,1 = 要畫的點 */
static const uint8_t font[][5] = {
    {  0,   0,   0,   0,   0}, /* 空白 */
    {  0,   0,  95,   0,   0}, /* ! */
    {  0,   7,   0,   7,   0}, /* " */
    { 20, 127,  20, 127,  20}, /* # */
    { 36,  42, 127,  42,  18}, /* $ */
    { 35,  19,   8, 100,  98}, /* % */
    { 54,  73,  85,  34,  80}, /* & */
    {  0,   5,   3,   0,   0}, /* ' */
    {  0,  28,  34,  65,   0}, /* ( */
    {  0,  65,  34,  28,   0}, /* ) */
    { 20,   8,  62,   8,  20}, /* 星號 */
    {  8,   8,  62,   8,   8}, /* + */
    {  0,  80,  48,   0,   0}, /* , */
    {  8,   8,   8,   8,   8}, /* - */
    {  0,  96,  96,   0,   0}, /* . */
    { 32,  16,   8,   4,   2}, /* 斜線 */
    { 62,  81,  73,  69,  62}, /* 0 */
    {  0,  66, 127,  64,   0}, /* 1 */
    { 66,  97,  81,  73,  70}, /* 2 */
    { 33,  65,  69,  75,  49}, /* 3 */
    { 24,  20,  18, 127,  16}, /* 4 */
    { 39,  69,  69,  69,  57}, /* 5 */
    { 60,  74,  73,  73,  48}, /* 6 */
    {  1, 113,   9,   5,   3}, /* 7 */
    { 54,  73,  73,  73,  54}, /* 8 */
    {  6,  73,  73,  41,  30}, /* 9 */
    {  0,  54,  54,   0,   0}, /* : */
    {  0,  86,  54,   0,   0}, /* ; */
    {  8,  20,  34,  65,   0}, /* < */
    { 20,  20,  20,  20,  20}, /* = */
    {  0,  65,  34,  20,   8}, /* > */
    {  2,   1,  81,   9,   6}, /* ? */
    { 50,  73, 121,  65,  62}, /* @ */
    {126,  17,  17,  17, 126}, /* A */
    {127,  73,  73,  73,  54}, /* B */
    { 62,  65,  65,  65,  34}, /* C */
    {127,  65,  65,  34,  28}, /* D */
    {127,  73,  73,  73,  65}, /* E */
    {127,   9,   9,   9,   1}, /* F */
    { 62,  65,  73,  73, 122}, /* G */
    {127,   8,   8,   8, 127}, /* H */
    {  0,  65, 127,  65,   0}, /* I */
    { 32,  64,  65,  63,   1}, /* J */
    {127,   8,  20,  34,  65}, /* K */
    {127,  64,  64,  64,  64}, /* L */
    {127,   2,  12,   2, 127}, /* M */
    {127,   4,   8,  16, 127}, /* N */
    { 62,  65,  65,  65,  62}, /* O */
    {127,   9,   9,   9,   6}, /* P */
    { 62,  65,  81,  33,  94}, /* Q */
    {127,   9,  25,  41,  70}, /* R */
    { 70,  73,  73,  73,  49}, /* S */
    {  1,   1, 127,   1,   1}, /* T */
    { 63,  64,  64,  64,  63}, /* U */
    { 31,  32,  64,  32,  31}, /* V */
    { 63,  64,  56,  64,  63}, /* W */
    { 99,  20,   8,  20,  99}, /* X */
    {  7,   8, 112,   8,   7}, /* Y */
    { 97,  81,  73,  69,  67}, /* Z */
};

/* 把一個矩形填成同一個顏色。所有繪圖最後都由這裡寫入 framebuffer */
static void fill(int x, int y, int w, int h, int colour)
{
    for (int row = y; row < y + h; row++)
    {
        for (int col = x; col < x + w; col++)
        {
            if (col >= 0 && col < W && row >= 0 && row < H)
            {
                fb[row * W + col] = (uint8_t)colour;
            }
        }
    }
}

/* 字型中某一點是否要畫;字型沒有的字(例如小寫)視為空白 */
static int fontDot(char c, int col, int row)
{
    if (c < ' ' || c > 'Z' || col >= 5)
    {
        return 0;
    }
    return font[c - ' '][col] >> row & 1;
}

/* 畫一個字:每一點放大成 2x2,連同字距共 12x16 */
static void drawChar(int x, int y, char c, int colour, int background)
{
    for (int col = 0; col < 6; col++)
    {
        for (int row = 0; row < 8; row++)
        {
            fill(x + col * 2, y + row * 2, 2, 2, fontDot(c, col, row) ? colour : background);
        }
    }
}

static void text(int x, int y, const char *s, int colour, int background)
{
    for (; *s; s++)
    {
        drawChar(x, y, *s, colour, background);
        x += 12;
    }
}

/* 畫出開機畫面:標題列、右側選色區、下方狀態列 */
static void drawScreen(void)
{
    fill(0, 0, W, H, BLACK);
    fill(0, 0, W, TITLE_HEIGHT, BLUE);
    text(8, 4, "STM32F746G-DISCO  TOUCH TO DRAW", WHITE, BLUE);
    for (int i = 0; i < PALETTE_COUNT; i++)
    {
        fill(PALETTE_LEFT, PALETTE_TOP + i * PALETTE_STEP, 36, 32, i + 1);
    }
    fill(0, STATUS_TOP, W, H - STATUS_TOP, GREY);
}

/* ---------------------------------------------------------------- 初始化 */

/* 等待暫存器的某個位元變成 1 */
#define WAIT_BIT(reg, bit) \
    while (!((reg) >> (bit) & 1)) \
    { \
    }

/* 25 MHz ÷ 25 x 432 ÷ 2 = 216 MHz */
static void clockInit(void)
{
    RCC_APB1ENR |= 1 << 28;                     /* 電源控制 */
    (void)RCC_APB1ENR;

    RCC_CR |= 1 << 16;                          /* 啟動外部石英 HSE */
    WAIT_BIT(RCC_CR, 17);
    RCC_PLLCFGR = 25 | 432 << 6 | 0 << 16 | 1 << 22 | 9 << 24;
    RCC_CR |= 1 << 24;                          /* 啟動 PLL */
    WAIT_BIT(RCC_CR, 25);

    PWR_CR1 |= 1 << 16;                         /* over-drive:超過 180 MHz 時需要 */
    WAIT_BIT(PWR_CSR1, 16);
    PWR_CR1 |= 1 << 17;
    WAIT_BIT(PWR_CSR1, 17);

    FLASH_ACR = 7 | 1 << 8 | 1 << 9;            /* Flash 等待 7 個週期 */
    while ((FLASH_ACR & 15) != 7)
    {
    }

    RCC_CFGR = 5 << 10 | 4 << 13;               /* APB1 = 54 MHz、APB2 = 108 MHz */
    RCC_CFGR |= 2;                              /* CPU 改用 PLL */
    while ((RCC_CFGR >> 2 & 3) != 2)
    {
    }

    RCC_PLLSAICFGR = 192 << 6 | 1 << 16 | 4 << 24 | 5 << 28;    /* LCD 9.6 MHz */
    RCC_DCKCFGR1 = 1 << 16;
    RCC_CR |= 1 << 28;
    WAIT_BIT(RCC_CR, 29);
}

static void peripheralClocksInit(void)
{
    RCC_AHB1ENR |= GPIO_CLOCKS;
    RCC_APB1ENR |= 1 << 1 | 1 << 23;            /* TIM3、I2C3 */
    RCC_APB2ENR |= 1 << 4 | 1 << 10 | 1 << 26;  /* USART1、ADC3、LTDC */
    (void)RCC_APB2ENR;
}

static void lcdPinsInit(void)
{
    static const struct
    {
        char port;
        uint8_t af;
        uint16_t pins;                          /* 位元 n = 第 n 腳 */
    } groups[] = {
        {'E', 14, 0x0010}, {'G', 9, 0x1000}, {'I', 14, 0xC600}, {'J', 14, 0xEFFF}, {'K', 14, 0x00F7},
    };
    for (int i = 0; i < 5; i++)
    {
        for (int n = 0; n < 16; n++)
        {
            if (groups[i].pins >> n & 1)
            {
                pin(groups[i].port, n, AF, groups[i].af, 0);
            }
        }
    }
    pin('I', 12, OUT, 0, 0);                    /* LCD_DISP */
    pin('K', 3, OUT, 0, 0);                     /* 背光 */
    put('I', 12, 1);
    put('K', 3, 1);
}

/* 設定並啟動 LTDC。之後由硬體自己重複讀取 fb,不需要再呼叫 */
static void lcdInit(void)
{
    lcdPinsInit();

    /* 掃描時序:左上角的有效像素在 (41+13, 10+2) */
    LTDC_SSCR = 40 << 16 | 9;
    LTDC_BPCR = 53 << 16 | 11;
    LTDC_AWCR = 533 << 16 | 283;
    LTDC_TWCR = 565 << 16 | 285;

    /* 圖層 1:佔滿整個畫面,像素格式 5 = 每點 8 位元色號 */
    LTDC_L1WHPCR = 533 << 16 | 54;
    LTDC_L1WVPCR = 283 << 16 | 12;
    LTDC_L1PFCR = 5;
    LTDC_L1CACR = 255;
    LTDC_L1BFCR = 4 << 8 | 5;
    LTDC_L1CFBAR = (uint32_t)fb;
    LTDC_L1CFBLR = W << 16 | (W + 3);
    LTDC_L1CFBLNR = H;
    for (uint32_t i = 0; i < 8; i++)
    {
        LTDC_L1CLUTWR = i << 24 | palette[i];
    }

    LTDC_L1CR = 1 | 1 << 4;                     /* 開啟圖層與顏色表 */
    LTDC_SRCR = 1;
    LTDC_GCR |= 1;                              /* 啟動 LTDC */
}

static void uart1Init(void)
{
    pin('A', 9, AF, 7, 0);                      /* TX */
    pin('B', 7, AF, 7, PULLUP);                 /* RX */
    uartInit(USART1, 108000000, 115200);
}

static void i2c3Init(void)
{
    pin('H', 7, AF, 4, OPENDRAIN);              /* SCL */
    pin('H', 8, AF, 4, OPENDRAIN);              /* SDA */
    I2C3_TIMINGR = 0x40912732;
    I2C3_CR1 = 1;
}

/* TIM3 CH1:108 MHz ÷ 108 ÷ 1000 = 1 kHz PWM */
static void pwmInit(void)
{
    pin('B', 4, AF, 2, 0);
    TIM3_PSC = 107;
    TIM3_ARR = 999;
    TIM3_CCMR1 = 6 << 4 | 8;
    TIM3_CCER = 1;
    TIM3_EGR = 1;
    TIM3_CR1 = 0x81;
}

static void adcInit(void)
{
    pin('A', 0, ANALOG, 0, 0);
    ADC_CCR = 1 << 16;
    ADC3_SMPR2 = 7;
    ADC3_CR2 = 1;
}

/* ---------------------------------------------------------------- 觸控 (FT5336) */
#define TOUCH_ADDRESS 0x70                      /* 7 位元位址 0x38 左移一位 */

/* 從觸控晶片的暫存器 reg 開始連續讀 n 個位元組;晶片沒有回應時傳回 0 */
static int touchRead(uint8_t reg, uint8_t *data, int n)
{
    I2C3_ICR = 0x38;
    I2C3_CR2 = TOUCH_ADDRESS | 1 << 16 | 1 << 13;       /* 寫 1 個位元組:暫存器位址 */
    while (!(I2C3_ISR & 0x12))                          /* 等待可以寫入,或 NACK */
    {
    }
    if (I2C3_ISR & 0x10)
    {
        I2C3_ICR = 0x30;
        return 0;
    }
    I2C3_TXDR = reg;
    WAIT_BIT(I2C3_ISR, 6);

    I2C3_CR2 = TOUCH_ADDRESS | 1 << 10 | (uint32_t)n << 16 | 1 << 25 | 1 << 13;
    while (n--)
    {
        WAIT_BIT(I2C3_ISR, 2);
        *data++ = (uint8_t)I2C3_RXDR;
    }
    WAIT_BIT(I2C3_ISR, 5);
    return 1;
}

/* 讀取手指座標;沒有碰到時傳回 0 */
static int touchPosition(int *x, int *y)
{
    uint8_t d[5];
    if (!touchRead(2, d, 5) || !(d[0] & 15))
    {
        return 0;
    }
    *y = (d[1] & 15) << 8 | d[2];               /* FT5336 的 X/Y 與螢幕相反 */
    *x = (d[3] & 15) << 8 | d[4];
    return 1;
}

/* ---------------------------------------------------------------- 小畫家 */
static int penX = -1, penY = -1;                /* 上一點;penX = -1 表示筆已離開 */
static int penColour = YELLOW;

static int absolute(int v)
{
    return v < 0 ? -v : v;
}

static void drawDot(int x, int y)
{
    if (y > 26 && y < 245)
    {
        fill(x - 1, y - 1, x < 438 ? 4 : 2, 4, penColour);
    }
}

/* 從 (x0, y0) 到 (x1, y1) 每隔一個像素畫一點,手指移動很快時線也不會斷 */
static void drawLine(int x0, int y0, int x1, int y1)
{
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int steps = absolute(dx) > absolute(dy) ? absolute(dx) : absolute(dy);
    if (steps == 0)
    {
        drawDot(x0, y0);
        return;
    }
    for (int i = 0; i <= steps; i++)
    {
        drawDot(x0 + dx * i / steps, y0 + dy * i / steps);
    }
}

static void chooseColour(int y)
{
    const int i = (y - PALETTE_TOP) / PALETTE_STEP;
    if (y >= PALETTE_TOP && i < PALETTE_COUNT)
    {
        penColour = i + 1;
    }
}

/* 每 10 ms 呼叫一次:讀取觸控,選色或畫線 */
static void updateTouch(void)
{
    int x, y;
    if (!touchPosition(&x, &y))
    {
        penX = -1;
        return;
    }
    if (x >= PALETTE_LEFT)
    {
        chooseColour(y);
        penX = -1;
        return;
    }
    if (y <= 26 || y >= 246)
    {
        return;
    }
    if (penX < 0)                               /* 剛碰到螢幕:從這一點開始 */
    {
        penX = x;
        penY = y;
    }
    drawLine(penX, penY, x, y);
    penX = x;
    penY = y;
}

/* ---------------------------------------------------------------- 狀態回報 */
static int readA0(void)
{
    ADC3_CR2 |= 1 << 30;                        /* 開始轉換 */
    WAIT_BIT(ADC3_SR, 1);
    return (int)ADC3_DR;
}

/* 在狀態列顯示 A0 的數值與長條 */
static void drawA0(int value)
{
    char line[20];
    char *o = str(line, "A0=");
    o = num(o, value);
    str(o, "    ");
    text(8, 252, line, WHITE, GREY);
    fill(120, 254, 300, 12, BLACK);
    fill(120, 254, value * 300 / 4095, 12, GREEN);
}

static void sendReport(uint32_t time, int a0)
{
    char line[80];
    char *o = str(line, "t=");
    o = num(o, (int)time);
    o = str(o, " adc=");
    o = num(o, a0);
    o = str(o, " touch=");
    o = num(o, penX);
    o = str(o, ",");
    o = num(o, penY);
    str(o, "\r\n");
    uartPut(USART1, line);
}

static void sendGreeting(void)
{
    uint8_t id = 0;
    touchRead(0xA8, &id, 1);

    char line[80];
    char *o = str(line, "\r\nSTM32F746G-DISCO demo\r\nTOUCH ID=");
    o = num(o, id);
    str(o, "\r\n");
    uartPut(USART1, line);
}

/* ---------------------------------------------------------------- 主程式 */

/* 距離上次是否已滿 period 毫秒;是的話更新 last */
static int every(uint32_t now, uint32_t *last, uint32_t period)
{
    if (now - *last < period)
    {
        return 0;
    }
    *last += period;
    return 1;
}

/* D3 的 PWM 佔空比:1 秒漸亮、1 秒漸暗 */
static void updatePwm(uint32_t time)
{
    const uint32_t step = time % 1000;
    TIM3_CCR1 = time % 2000 < 1000 ? step : 999 - step;
}

int main(void)
{
    clockInit();
    peripheralClocksInit();
    systick(216000000);
    pin('I', 1, OUT, 0, 0);                     /* LD1 */
    pin('I', 11, IN, 0, 0);                     /* 藍色按鍵 B1 */
    pin('I', 13, IN, 0, 0);                     /* 觸控 INT(未使用,以輪詢讀取) */
    uart1Init();
    i2c3Init();
    pwmInit();
    adcInit();
    drawScreen();                               /* 先畫好背景,再開啟螢幕 */
    lcdInit();
    sendGreeting();

    uint32_t ledTime = 0, touchTime = 0, reportTime = 0;
    int led = 0;
    for (;;)
    {
        __asm volatile("wfi");                  /* 休眠到下一次中斷(每 1 ms 的 SysTick) */
        const uint32_t now = ms;
        if (every(now, &ledTime, 250))
        {
            led = !led;
            put('I', 1, led);
        }
        updatePwm(now);
        if (get('I', 11))
        {
            drawScreen();
            penX = -1;
        }
        if (every(now, &touchTime, 10))
        {
            updateTouch();
        }
        if (every(now, &reportTime, 500))
        {
            const int a0 = readA0();
            drawA0(a0);
            sendReport(now, a0);
        }
    }
}
