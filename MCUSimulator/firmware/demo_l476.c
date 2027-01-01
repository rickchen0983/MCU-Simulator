/* STM32L476G-DISCO 示範:HSI16 → PLL 80 MHz
 *   玻璃 LCD 捲動文字(由序列埠輸入可更換)、LD5 (PE8) 1 kHz PWM 呼吸燈、LD4 (PB2) 閃爍
 *   搖桿:上/下改變閃爍速度,左/右改變捲動方向,中鍵恢復預設文字
 *   USART2 (PD5/PD6) 115200 每 500 ms 回報;SPI2 每 100 ms 讀取陀螺儀 (CS = PD7)
 *
 * 各暫存器在 ST 手冊 RM0351 的章節見 docs/registers.md */
#include "board.h"
#include "common/glassfont.h"

/* ---------------------------------------------------------------- 周邊位址與暫存器
 * 名稱與 ST 參考手冊 RM0351 相同 */
#define USART2 0x40004400u
#define FLASH_ACR    REG(0x40022000)
#define PWR_CR1      REG(0x40007000)

#define RCC 0x40021000u
#define RCC_CR       REG(RCC + 0x00)
#define RCC_CFGR     REG(RCC + 0x08)
#define RCC_PLLCFGR  REG(RCC + 0x0C)
#define RCC_AHB2ENR  REG(RCC + 0x4C)
#define RCC_APB1ENR1 REG(RCC + 0x58)
#define RCC_APB2ENR  REG(RCC + 0x60)
#define RCC_BDCR     REG(RCC + 0x90)
#define RCC_CSR      REG(RCC + 0x94)

#define SPI2 0x40003800u
#define SPI2_CR1     REG(SPI2 + 0x00)
#define SPI2_CR2     REG(SPI2 + 0x04)
#define SPI2_SR      REG(SPI2 + 0x08)
#define SPI2_DR8     (*(volatile uint8_t *)(SPI2 + 0x0C))   /* 以 8 位元存取,一次一個位元組 */

#define TIM1 0x40012C00u
#define TIM1_CR1     REG(TIM1 + 0x00)
#define TIM1_EGR     REG(TIM1 + 0x14)
#define TIM1_CCMR1   REG(TIM1 + 0x18)
#define TIM1_CCER    REG(TIM1 + 0x20)
#define TIM1_PSC     REG(TIM1 + 0x28)
#define TIM1_ARR     REG(TIM1 + 0x2C)
#define TIM1_CCR1    REG(TIM1 + 0x34)
#define TIM1_BDTR    REG(TIM1 + 0x44)

#define LCD 0x40002400u
#define LCD_CR       REG(LCD + 0x00)
#define LCD_FCR      REG(LCD + 0x04)
#define LCD_SR       REG(LCD + 0x08)
#define LCD_RAM(i)   REG(LCD + 0x14 + (i) * 4)

/* 等待暫存器的某個位元變成 1 */
#define WAIT_BIT(reg, bit) \
    while (!((reg) >> (bit) & 1)) \
    { \
    }

/* 等待暫存器的某個位元變成 0 */
#define WAIT_BIT_CLEAR(reg, bit) \
    while ((reg) >> (bit) & 1) \
    { \
    }

/* ---------------------------------------------------------------- 初始化 */

/* HSI 16 MHz x 10 ÷ 2 = 80 MHz */
static void clockInit(void)
{
    RCC_CR |= 1 << 8;                           /* 啟動內部 16 MHz HSI */
    WAIT_BIT(RCC_CR, 10);
    FLASH_ACR = (FLASH_ACR & ~7u) | 4;          /* Flash 等待 4 個週期 */
    while ((FLASH_ACR & 7) != 4)
    {
    }
    RCC_PLLCFGR = 2 | 10 << 8 | 1 << 24;        /* 來源 HSI,N = 10,R = 2 */
    RCC_CR |= 1 << 24;                          /* 啟動 PLL */
    WAIT_BIT(RCC_CR, 25);
    RCC_CFGR |= 3;                              /* CPU 改用 PLL */
    while ((RCC_CFGR >> 2 & 3) != 3)
    {
    }
}

static void peripheralClocksInit(void)
{
    RCC_AHB2ENR |= 0x1F;                                    /* GPIOA ~ GPIOE */
    RCC_APB1ENR1 |= 1 << 9 | 1 << 14 | 1 << 17 | 1 << 28;   /* LCD、SPI2、USART2、PWR */
    RCC_APB2ENR |= 1 << 11;                                 /* TIM1 */
    (void)RCC_APB2ENR;
}

static void ledAndJoystickInit(void)
{
    pin('B', 2, OUT, 0, 0);                     /* LD4 */
    pin('E', 8, AF, 1, 0);                      /* LD5:TIM1_CH1N */
    pin('A', 0, IN, 0, PULLDOWN);               /* 搖桿中鍵 */
    pin('A', 1, IN, 0, PULLDOWN);               /* 左 */
    pin('A', 2, IN, 0, PULLDOWN);               /* 右 */
    pin('A', 3, IN, 0, PULLDOWN);               /* 上 */
    pin('A', 5, IN, 0, PULLDOWN);               /* 下 */
}

static void uart2Init(void)
{
    pin('D', 5, AF, 7, 0);                      /* TX */
    pin('D', 6, AF, 7, PULLUP);                 /* RX */
    uartInit(USART2, 80000000, 115200);
    uartIrqOn(USART2, 38);
}

/* 晶片選擇腳:先輸出 1(不選取)再設成輸出,避免短暫誤選 */
static void chipSelectInit(char port, int n)
{
    put(port, n, 1);
    pin(port, n, OUT, 0, 0);
}

static void spi2Init(void)
{
    chipSelectInit('D', 7);                     /* 陀螺儀 */
    chipSelectInit('E', 0);                     /* 同一組 SPI 上的磁力計 */
    chipSelectInit('C', 0);                     /* 同一組 SPI 上的加速度計 */
    pin('D', 1, AF, 5, 0);                      /* SCK */
    pin('D', 3, AF, 5, 0);                      /* MISO */
    pin('D', 4, AF, 5, 0);                      /* MOSI */
    SPI2_CR2 = 7 << 8 | 1 << 12;                /* 每筆 8 位元 */
    SPI2_CR1 = 1 << 2 | 3 << 3 | 3 << 8 | 1 << 6;   /* 主模式、80 MHz ÷ 16 = 5 MHz、軟體控制 CS、啟動 */
}

/* TIM1 CH1N:80 MHz ÷ 80 ÷ 1000 = 1 kHz PWM */
static void pwmInit(void)
{
    TIM1_PSC = 79;
    TIM1_ARR = 999;
    TIM1_CCMR1 = 6 << 4 | 8;                    /* PWM 模式 1 */
    TIM1_CCER = 4;                              /* 開啟互補輸出 CH1N */
    TIM1_BDTR = 1 << 15;                        /* TIM1 還要開啟主輸出才會有訊號 */
    TIM1_EGR = 1;
    TIM1_CR1 = 0x81;
}

static void glassLcdPinsInit(void)
{
    static const struct
    {
        char port;
        uint16_t pins;                          /* 位元 n = 第 n 腳 */
    } groups[] = {
        {'A', 0x87C0}, {'B', 0xF233}, {'C', 0x01F8}, {'D', 0xFF00},
    };
    for (int i = 0; i < 4; i++)
    {
        for (int n = 0; n < 16; n++)
        {
            if (groups[i].pins >> n & 1)
            {
                pin(groups[i].port, n, AF, 11, 0);
            }
        }
    }
}

static void glassLcdInit(void)
{
    /* LCD 的時脈與 RTC 共用:使用內部低速振盪器 LSI */
    RCC_CSR |= 1;
    WAIT_BIT(RCC_CSR, 1);
    PWR_CR1 |= 1 << 8;                          /* 解除備份區的寫入保護,才能改 RCC_BDCR */
    WAIT_BIT(PWR_CR1, 8);
    RCC_BDCR |= 2 << 8 | 1 << 15;

    glassLcdPinsInit();
    LCD_FCR = 4 << 4 | 5 << 10 | 15 << 18;      /* 對比與更新頻率 */
    WAIT_BIT(LCD_SR, 5);
    LCD_CR = 2 << 5 | 3 << 2;                   /* 1/3 偏壓、4 個 COM */
    LCD_CR |= 1;
    WAIT_BIT(LCD_SR, 4);
}

/* ---------------------------------------------------------------- 陀螺儀 (L3GD20,SPI) */

/* 送出一個位元組,同時收回一個位元組 */
static uint8_t spi(uint8_t v)
{
    WAIT_BIT(SPI2_SR, 1);
    SPI2_DR8 = v;
    WAIT_BIT(SPI2_SR, 0);
    return SPI2_DR8;
}

/* 讀取陀螺儀的一個暫存器;位址的最高位元為 1 表示讀取 */
static uint8_t gyro(uint8_t reg)
{
    put('D', 7, 0);
    spi(0x80 | reg);
    const uint8_t v = spi(0);
    WAIT_BIT_CLEAR(SPI2_SR, 7);
    put('D', 7, 1);
    return v;
}

static int gyroX(void)
{
    const uint8_t low = gyro(0x28);
    const uint8_t high = gyro(0x29);
    return (int16_t)(low | high << 8);
}

/* ---------------------------------------------------------------- 玻璃 LCD */

/* 每位的 E/D/P/N、M/C/COL/DP、B/A/K/J、G/F/Q/H 所接的段 */
static const uint8_t seg[6][4] = {{4, 23, 22, 3},   {6, 13, 12, 5},   {15, 29, 28, 14},
                                  {31, 33, 32, 30}, {35, 25, 24, 34}, {17, 8, 9, 26}};

/* 把一個字的 14 段加入顯示資料,digit = 第幾位 (0 ~ 5) */
static void addGlyph(uint32_t *ram, int digit, char c)
{
    const uint16_t shape = glass(c);
    for (int com = 0; com < 4; com++)
    {
        for (int b = 0; b < 4; b++)
        {
            if (shape >> ((3 - com) * 4 + b) & 1)
            {
                const int s = seg[digit][b];
                ram[com * 2 + s / 32] |= 1u << s % 32;
            }
        }
    }
}

/* 從第 pos 個字開始顯示 6 個字,超過結尾時從頭接續 */
static void show(const char *t, int len, int pos)
{
    uint32_t ram[8] = {0};
    for (int d = 0; d < 6; d++)
    {
        addGlyph(ram, d, t[((pos + d) % len + len) % len]);
    }
    WAIT_BIT_CLEAR(LCD_SR, 2);                  /* 上一次的更新完成後才能寫入 */
    for (int i = 0; i < 8; i++)
    {
        LCD_RAM(i) = ram[i];
    }
    LCD_SR = 4;                                 /* 要求硬體更新顯示 */
}

/* ---------------------------------------------------------------- 捲動文字 */
static const char defaultText[] = "STM32L476 DISCOVERY   ";
static char text[40];
static int textLength;
static int scrollPos;
static int scrollDir = 1;
static int editing;                             /* 正在由序列埠輸入新文字 */

static void useDefaultText(void)
{
    for (textLength = 0; defaultText[textLength]; textLength++)
    {
        text[textLength] = defaultText[textLength];
    }
    scrollPos = 0;
}

/* 輸入完成:補上空白,讓捲動時頭尾分開 */
static void finishText(void)
{
    while (textLength < 6 || text[textLength - 1] != ' ')
    {
        text[textLength++] = ' ';
    }
    editing = 0;
    scrollPos = 0;
}

static void receiveChar(char c)
{
    if (!editing)
    {
        textLength = 0;
        editing = 1;
    }
    if (c == '\r' || c == '\n')
    {
        finishText();
    }
    else if (textLength < 32)
    {
        text[textLength++] = c;
    }
}

static void receiveText(void)
{
    for (int c = uartGet(); c >= 0; c = uartGet())
    {
        receiveChar((char)c);
    }
}

/* ---------------------------------------------------------------- 搖桿 */
enum { KEY_CENTER = 1, KEY_LEFT = 2, KEY_RIGHT = 4, KEY_UP = 8, KEY_DOWN = 16 };

static uint32_t blinkPeriod = 250;              /* LD4 每隔幾毫秒切換 */

static int readJoystick(void)
{
    return get('A', 0) | get('A', 1) << 1 | get('A', 2) << 2 | get('A', 3) << 3 | get('A', 5) << 4;
}

static void handleKeys(int keys)
{
    if (keys & KEY_CENTER)
    {
        useDefaultText();
    }
    if (keys & KEY_LEFT)
    {
        scrollDir = -1;
    }
    if (keys & KEY_RIGHT)
    {
        scrollDir = 1;
    }
    if (keys & KEY_UP && blinkPeriod > 50)
    {
        blinkPeriod /= 2;
    }
    if (keys & KEY_DOWN && blinkPeriod < 1000)
    {
        blinkPeriod *= 2;
    }
}

/* 只在按下的那一刻處理一次 */
static void updateJoystick(void)
{
    static int held;
    const int keys = readJoystick();
    if (keys != held && keys)
    {
        handleKeys(keys);
    }
    held = keys;
}

/* ---------------------------------------------------------------- 序列埠回報 */
static void sendGreeting(void)
{
    char line[80];
    char *o = str(line, "\r\nSTM32L476G-DISCO demo\r\nGYRO WHO_AM_I=");
    o = num(o, gyro(0x0F));
    str(o, "\r\n");
    uartPut(USART2, line);
}

static void sendReport(uint32_t time, int x)
{
    char line[80];
    char *o = str(line, "t=");
    o = num(o, (int)time);
    o = str(o, " led=");
    o = num(o, (int)blinkPeriod);
    o = str(o, " gyroX=");
    o = num(o, x);
    str(o, "\r\n");
    uartPut(USART2, line);
}

/* ---------------------------------------------------------------- 主程式 */
void IRQ_Dispatch(void)
{
    uartIrq(USART2);
}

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

/* LD5 的 PWM 佔空比:1 秒漸亮、1 秒漸暗 */
static void updatePwm(uint32_t time)
{
    const uint32_t step = time % 1000;
    TIM1_CCR1 = time % 2000 < 1000 ? step : 999 - step;
}

int main(void)
{
    clockInit();
    peripheralClocksInit();
    systick(80000000);
    ledAndJoystickInit();
    uart2Init();
    spi2Init();
    pwmInit();
    glassLcdInit();
    useDefaultText();
    sendGreeting();

    uint32_t ledTime = 0, scrollTime = 0, gyroTime = 0, reportTime = 0;
    int led = 0;
    int x = 0;
    for (;;)
    {
        __asm volatile("wfi");                  /* 休眠到下一次中斷 */
        const uint32_t now = ms;
        if (every(now, &ledTime, blinkPeriod))
        {
            led = !led;
            put('B', 2, led);
        }
        if (every(now, &scrollTime, 300))
        {
            show(text, textLength, scrollPos);
            scrollPos += scrollDir;
        }
        if (every(now, &gyroTime, 100))
        {
            x = gyroX();
        }
        updatePwm(now);
        updateJoystick();
        receiveText();
        if (every(now, &reportTime, 500))
        {
            sendReport(now, x);
        }
    }
}
