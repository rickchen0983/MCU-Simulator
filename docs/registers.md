# 示範韌體的暫存器與官方文件

示範韌體直接寫暫存器。這份文件列出每個暫存器在哪份官方文件的哪一章,以及程式填入的值代表什麼。

手冊屬於 ST 與 Arm 的著作,這裡不轉貼原文或截圖,只附官方連結與章節。說明文字與圖都是本專案自行整理。

- [參考的文件](#參考的文件)
- [怎麼用手冊查一個暫存器](#怎麼用手冊查一個暫存器)
- [F746:螢幕 LTDC](#f746螢幕-ltdc)
- [F746:其他周邊](#f746其他周邊)
- [L476](#l476)
- [Cortex-M 核心](#cortex-m-核心)
- [板子上的零件](#板子上的零件)

## 參考的文件

| 文件 | 內容 | 本文採用的版本 |
|---|---|---|
| [RM0385](https://www.st.com/resource/en/reference_manual/rm0385-stm32f75xxx-and-stm32f74xxx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf) | **STM32F746 參考手冊**:所有周邊與暫存器 | Rev 8 |
| [AN4861](https://www.st.com/resource/en/application_note/dm00287603-lcd-tft-display-controller-ltdc-on-stm32-mcus-stmicroelectronics.pdf) | LTDC 的使用方法與 framebuffer 的安排 | — |
| [UM1907](https://www.st.com/resource/en/user_manual/um1907-discovery-kit-with-stm32f746ng-mcu-stmicroelectronics.pdf) | STM32F746G-DISCO 使用手冊,含電路圖 | Rev 1 |
| DS10916,在 [STM32F746NG 產品頁](https://www.st.com/en/microcontrollers-microprocessors/stm32f746ng.html)下載 | STM32F746 資料手冊:每支腳位可以接哪些功能 | Rev 4 |
| RM0351,在 [STM32L476VG 產品頁](https://www.st.com/en/microcontrollers-microprocessors/stm32l476vg.html)下載 | **STM32L476 參考手冊** | Rev 7 |
| DS10198,在同一頁下載 | STM32L476 資料手冊 | Rev 8 |
| UM1879,在 [STM32L476G-DISCO 產品頁](https://www.st.com/en/evaluation-tools/32l476gdiscovery.html)下載 | STM32L476G-DISCO 使用手冊,含電路圖 | — |
| Arm DUI 0646、DUI 0553 | Cortex-M7、Cortex-M4 使用指南:SysTick、NVIC、FPU | 0646B、0553A |

ST 會更新手冊,**新版的頁碼可能不同,請以章節編號或暫存器名稱搜尋**。

兩種手冊的差別:

- **參考手冊 (RM)**:周邊怎麼運作、暫存器每個位元的意思。寫程式時最常查這份。
- **資料手冊 (DS)**:腳位、電氣特性。查「這支腳位要設成 AF 幾」時看這份。

## 怎麼用手冊查一個暫存器

以 `LTDC_L1CFBAR` 為例:

1. 在 RM0385 搜尋 `LTDC_LxCFBAR`。手冊用 `x` 代表圖層編號,會找到 18.7.22 節。
2. 看 **Address offset**:`0xAC + 0x80 × (x − 1)`,圖層 1 就是 `0xAC`。
3. 在 2.2.2 節的位址表查 LTDC 的起始位址:`0x40016800`。
4. 兩者相加,就是程式裡的 `REG(LTDC + 0xAC)`,也就是 `0x400168AC`。

`demo_f746.c` 中 46 個周邊暫存器的位址,都與 ST 官方標頭檔 `stm32f746xx.h` 逐一比對過,全部相符。

## F746:螢幕 LTDC

RM0385 第 18 章。18.4 節說明各項設定,18.7 節是暫存器。

### 像素資料從哪裡來

![CPU 寫入 fb,LTDC 依 CFBAR 的位址重複讀取並送到螢幕](images/ltdc-framebuffer.svg)

- **CFBAR 填的是畫面左上角那一點的位址**(18.7.22 節)。暫存器本身的位址固定,裡面的內容可以改。
- **CFBLR 有兩個數字**(18.7.23 節):高 16 位元是到下一列要前進的位元組數,低 16 位元是一列的位元組數**加 3**。480 點、每點 1 位元組時是 `480 << 16 | 483`。
- **圖層的設定寫完不會立刻使用**(18.7.6 節),要再寫 SRCR:位元 0 是立即生效,位元 1 是等這張畫面掃完再換。只有顏色表 CLUTWR 不需要。

### framebuffer 可以放在哪裡

| 文件 | 說明 |
|---|---|
| RM0385 2.1.12、2.3 節 | LTDC 可以讀取 SRAM1、SRAM2、DTCM、Flash 與外接記憶體。其中 DTCM 要經由 CPU 的 AHBS 匯流排 |
| AN4861 | 說明 framebuffer 的位置時列出 SRAM1、SRAM2 與外接記憶體,沒有列出 DTCM |

示範韌體的 framebuffer 是 480 × 272 = 130,560 位元組,DTCM 只有 65,536 位元組,放不下。因此固定放在從 `0x20010000` 開始的 SRAM1/SRAM2,由 [`stm32f746.ld`](../MCUSimulator/firmware/common/stm32f746.ld) 指定並檢查。

### 掃描時序

![一列的時序:同步 41、後沿 13、有效畫面 480、前沿 32](images/ltdc-timing.svg)

垂直方向的算法相同:同步 10、後沿 2、有效畫面 272、前沿 2。這些數字由螢幕面板決定,取自 ST 官方 BSP 的 `rk043fn48h.h`。

像素時脈 9.6 MHz ÷(566 × 286)≈ 每秒 59 張畫面。

### 暫存器

| 暫存器 | RM0385 | 頁 | 程式填入的值 |
|---|---|---|---|
| `LTDC_SSCR` | 18.7.1 | 521 | 同步寬度:水平 41 − 1、垂直 10 − 1 |
| `LTDC_BPCR` | 18.7.2 | 521 | 累加到後沿:53、11 |
| `LTDC_AWCR` | 18.7.3 | 522 | 累加到有效畫面:533、283 |
| `LTDC_TWCR` | 18.7.4 | 523 | 累加到整列與整張:565、285 |
| `LTDC_GCR` | 18.7.5 | 523 | 位元 0 = 1:啟動 LTDC |
| `LTDC_SRCR` | 18.7.6 | 525 | 位元 0 = 1:圖層設定立即生效 |
| `LTDC_L1CR` | 18.7.14 | 530 | 位元 0:開啟圖層;位元 4:使用顏色表 |
| `LTDC_L1WHPCR` | 18.7.15 | 531 | 圖層的左右邊界:54 ~ 533 |
| `LTDC_L1WVPCR` | 18.7.16 | 532 | 圖層的上下邊界:12 ~ 283 |
| `LTDC_L1PFCR` | 18.7.18 | 533 | 5 = L8,每點 1 位元組的色號 |
| `LTDC_L1CACR` | 18.7.19 | 534 | 255 = 完全不透明 |
| `LTDC_L1BFCR` | 18.7.21 | 536 | 4 與 5:依 CACR 的不透明度混色 |
| `LTDC_L1CFBAR` | 18.7.22 | 537 | `fb` 的位址 |
| `LTDC_L1CFBLR` | 18.7.23 | 537 | 每列位元組數 |
| `LTDC_L1CFBLNR` | 18.7.24 | 538 | 272 列 |
| `LTDC_L1CLUTWR` | 18.7.25 | 539 | 高 8 位元是色號,其餘是紅綠藍 |

`LTDC_L1PFCR` 可選的格式:

| 值 | 格式 | 每點位元組 | 整個螢幕 |
|---|---|---|---|
| 0 | ARGB8888 | 4 | 510 KB |
| 1 | RGB888 | 3 | 383 KB |
| 2 | RGB565 | 2 | 255 KB |
| **5** | **L8(色號 + 顏色表)** | **1** | **128 KB** |

內部 SRAM1 加 SRAM2 只有 256 KB,所以示範韌體選擇 L8。

## F746:其他周邊

### 系統時脈 216 MHz

25 MHz ÷ 25 × 432 ÷ 2 = 216 MHz,公式在 5.3.2 節。

| 暫存器 | RM0385 | 頁 | 程式做的事 |
|---|---|---|---|
| `RCC_CR` | 5.3.1 | 143 | 啟動 HSE、PLL、PLLSAI,並等待就緒 |
| `RCC_PLLCFGR` | 5.3.2 | 146 | M = 25、N = 432、P = 2、Q = 9,來源 HSE |
| `RCC_CFGR` | 5.3.3 | 148 | CPU 改用 PLL;APB1 ÷ 4、APB2 ÷ 2 |
| `RCC_PLLSAICFGR` | 5.3.24 | 190 | 螢幕時脈:25 ÷ 25 × 192 ÷ 5 = 38.4 MHz |
| `RCC_DCKCFGR1` | 5.3.25 | 191 | 再 ÷ 4 = 9.6 MHz |
| `PWR_CR1`、`PWR_CSR1` | 4.4.1、4.4.2 | 123、125 | over-drive。先開 ODEN,等 ODRDY 後才能開 ODSWEN |
| `FLASH_ACR` | 3.7.1 | 91 | 等待 7 個週期。各頻率需要幾個,見 3.3.2 節的表格 |

### 周邊時脈與腳位

| 暫存器 | RM0385 | 頁 | 程式做的事 |
|---|---|---|---|
| `RCC_AHB1ENR` | 5.3.10 | 163 | 開啟 GPIOA ~ GPIOK |
| `RCC_APB1ENR` | 5.3.13 | 166 | 開啟 TIM3、I2C3、PWR |
| `RCC_APB2ENR` | 5.3.14 | 170 | 開啟 USART1、ADC3、LTDC |
| `GPIOx_MODER` | 6.4.1 | 208 | 輸入、輸出、替代功能、類比 |
| `GPIOx_IDR` | 6.4.5 | 210 | 讀取腳位 |
| `GPIOx_BSRR` | 6.4.7 | 210 | 低 16 位元輸出 1,高 16 位元輸出 0 |
| `GPIOx_AFRL` | 6.4.9 | 212 | 選擇替代功能 |

`pin('E', 4, AF, 14, 0)` 的 14 來自資料手冊 DS10916 的「alternate function mapping」表格。**周邊的時脈沒有先打開時,寫入它的暫存器沒有作用**,這是最常見的錯誤。

### 觸控 I2C3

| 暫存器 | RM0385 | 頁 | 程式做的事 |
|---|---|---|---|
| `I2C3_CR1` | 30.7.1 | 1007 | 啟動 |
| `I2C3_CR2` | 30.7.2 | 1010 | 位址、長度、讀或寫、START |
| `I2C3_TIMINGR` | 30.7.5 | 1015 | 約 100 kHz。設定範例見 30.4.9 節 |
| `I2C3_ISR` | 30.7.7 | 1017 | 位元 1 可寫入、2 收到資料、4 沒有回應、5 結束、6 傳送完成 |
| `I2C3_ICR` | 30.7.8 | 1019 | 清除旗標 |
| `I2C3_RXDR`、`I2C3_TXDR` | 30.7.10、30.7.11 | 1021 | 收、送資料 |

### PWM、ADC、序列埠

| 暫存器 | RM0385 | 頁 | 程式做的事 |
|---|---|---|---|
| `TIM3_PSC`、`TIM3_ARR` | 23.4.11、23.4.12 | 805 | 108 MHz ÷ 108 ÷ 1000 = 1 kHz |
| `TIM3_CCMR1` | 23.4.7 | 797 | PWM 模式 1 |
| `TIM3_CCER` | 23.4.9 | 803 | 開啟 CH1 輸出 |
| `TIM3_CCR1` | 23.4.13 | 806 | 佔空比 |
| `TIM3_CR1`、`TIM3_EGR` | 23.4.1、23.4.6 | 788、796 | 啟動、載入設定 |
| `ADC3_CR2` | 15.13.3 | 446 | 位元 0 開啟 ADC、位元 30 開始轉換 |
| `ADC3_SR`、`ADC3_DR` | 15.13.1、15.13.14 | 443、454 | 等待完成、讀取結果 |
| `ADC3_SMPR2`、`ADC_CCR` | 15.13.5、15.13.16 | 449、455 | 取樣時間、時脈除頻 |
| `USART_CR1`、`USART_BRR` | 31.8.1、31.8.4 | 1067、1076 | 啟動、鮑率(計算見 31.5.4 節) |
| `USART_ISR`、`USART_RDR`、`USART_TDR` | 31.8.8、31.8.10、31.8.11 | 1080、1085、1086 | 狀態、收、送 |

## L476

| 功能 | 暫存器 | RM0351 | 頁 |
|---|---|---|---|
| 時脈 80 MHz:16 × 10 ÷ 2 | `RCC_CR`、`RCC_CFGR`、`RCC_PLLCFGR` | 6.4.1、6.4.3、6.4.4 | 223、227、229 |
| Flash 等待週期 | `FLASH_ACR` | 3.7.1 | 124 |
| 周邊時脈 | `RCC_AHB2ENR`、`RCC_APB1ENR1`、`RCC_APB2ENR` | 6.4.17、6.4.19、6.4.21 | 251、253、258 |
| 玻璃 LCD 的時脈 | `RCC_BDCR`、`RCC_CSR`、`PWR_CR1` | 6.4.29、6.4.30、5.4.1 | 272、274、184 |
| 玻璃 LCD | `LCD_CR`、`LCD_FCR`、`LCD_SR`、`LCD_RAM` | 25.6.1 ~ 25.6.3、25.6.5 | 793、794、797、798 |
| 陀螺儀 SPI2 | `SPI2_CR1`、`SPI2_CR2`、`SPI2_SR`、`SPI2_DR8` | 42.6.1 ~ 42.6.4 | 1476、1478、1480、1481 |
| PWM TIM1 | `TIM1_CCMR1`、`TIM1_CCR1`、`TIM1_BDTR` | 30.4.8、30.4.16、30.4.20 | 981、991、993 |
| 序列埠 | `USART_BRR`、`USART_ISR` | 40.8.4、40.8.8 | 1395、1399 |

容易忽略的三件事:

- **LCD 的時脈與 RTC 共用**,由 `RCC_BDCR` 選擇。這個暫存器有寫入保護,要先設定 `PWR_CR1` 的 DBP 位元。
- **寫完 `LCD_RAM` 要設定 `LCD_SR` 的 UDR 位元**(位元 2),畫面才會更新。
- **TIM1 比一般計時器多一個總開關**:`TIM1_BDTR` 的 MOE(位元 15)沒有開啟時,腳位不會有 PWM。

## Cortex-M 核心

這些不在 ST 的參考手冊裡,要查 Arm 的文件。兩塊板子相同。

| 位址 | 名稱 | 文件 | 程式做的事 |
|---|---|---|---|
| `0xE000E010` | `SYST_CSR` | DUI 0646 第 4.4 節 | 啟動 SysTick 與它的中斷 |
| `0xE000E014` | `SYST_RVR` | 同上 | 每次倒數的起始值:時脈 ÷ 1000 − 1,即 1 ms |
| `0xE000E018` | `SYST_CVR` | 同上 | 目前的數值,寫入會歸零 |
| `0xE000E100` | `NVIC_ISER0` | DUI 0646 第 4.2 節 | 允許中斷(L476 接收序列埠) |
| `0xE000ED88` | `CPACR` | DUI 0646 第 4.7 節(M4:DUI 0553 第 4.6 節) | 開啟浮點運算器 |

## 板子上的零件

| 零件 | 程式用到的值 | 依據 |
|---|---|---|
| F746 觸控晶片 FT5336 | I2C 位址 `0x70`、ID 暫存器 `0xA8` = `0x51` | UM1907 的電路圖(Figure 31)、ST BSP 的 `ft5336.h` |
| F746 螢幕 RK043FN48H | 掃描時序、480 × 272 | ST BSP 的 `rk043fn48h.h` |
| L476 陀螺儀 L3GD20 | ID 暫存器 `0x0F` = `0xD4` | ST BSP 的 `l3gd20.h` |
| L476 玻璃 LCD | 每個字的 14 段對應到哪條線 | ST BSP 的 `stm32l476g_discovery_glass_lcd.c` |

ST BSP 在 [STM32CubeF7](https://github.com/STMicroelectronics/STM32CubeF7) 與 [STM32CubeL4](https://github.com/STMicroelectronics/STM32CubeL4) 的 `Drivers/BSP`。
