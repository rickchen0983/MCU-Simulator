# Cortex-M0 模擬器(STM32F030R8)

在瀏覽器裡執行並除錯真正的 STM32F030 韌體。用 Edge 或 Chrome 直接開啟 `index.html` 即可,不需安裝、不需伺服器。

## 使用

1. 按「載入韌體…」或把檔案拖進視窗。支援 `.elf` / `.axf`(含函式與變數名稱,建議使用)、`.hex`、`.bin`(視為從 0x08000000 開始)。
2. 重新編譯後按「重新讀取」,會載入同一個檔案並保留設在函式開頭的中斷點。
3. 快捷鍵:F5 執行/暫停、F10 單步、F11 跨越、Shift+F11 跳出。

| 功能 | 說明 |
|---|---|
| 中斷點 | 點反組譯左側;上限不像實體晶片只有 4 個 |
| 監看點 | 「變數」分頁的「寫入時暫停」 |
| 診斷 | 指出 HardFault 原因與位置、周邊時脈未開、腳位未設 AF、UART 溢位、Flash 等待週期不足等 |
| 序列埠 | 依 BRR 設定的鮑率收發;也顯示 semihosting 輸出 |
| 開發板 | PA5 LED、PC13 按鍵、任意腳位外部輸入、ADC 電壓 |

## 模擬範圍

- **完整**:ARMv6-M 指令集、例外與 NVIC(優先權、巢狀、tail-chaining、PSP/MSP)、SysTick、HardFault/Lockup
- **有行為**:RCC 時脈樹、GPIO、EXTI、SYSCFG、USART1/2、TIM1/3/6/14/15/16/17(計數、比較、PWM)、ADC(軟體觸發)、Flash 抹寫、IWDG、CRC、軟體重置
- **尚未模擬**(會在「診斷」警告):DMA、SPI、I2C、RTC、WWDG、計時器輸入捕捉/中央對齊/從模式、ADC 硬體觸發與類比看門狗、Stop/Standby 低功耗

### 時序準確度

指令週期採 Cortex-M0 技術手冊的數值,中斷進入為 16 週期。**沒有**模擬 Flash 等待週期與匯流排競爭,因此 48 MHz(1 wait state)下,真實晶片執行程式會比模擬器慢;計時器、SysTick、UART 的時間則不受影響。振盪器與 PLL 視為立即穩定。例外返回與 tail-chaining 的週期數是近似值。

## 開發

```
js/cpu.js      指令執行與例外        js/machine.js  記憶體、匯流排、排程、除錯
js/periph.js   周邊                  js/disasm.js   反組譯
js/loader.js   ELF / HEX / BIN       js/app.js      介面
```

```
python tools/build.py        編譯示範與測試韌體(自動尋找 STM32CubeIDE 的 GCC,或設 ARM_GCC)
python tests/run_tests.py    核心測試
python tests/ui_check.py     介面測試
```

測試需要 Python 套件 playwright(使用系統的 Edge)與主機 gcc。對照來源:objdump(反組譯)、主機 GCC 編譯的同一份程式(運算)、ST 官方 SVD(暫存器位址)。
