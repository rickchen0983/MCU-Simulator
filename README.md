# MCU 模擬器

在電腦上執行並除錯 STM32 韌體,不需要實體板。以 C++20 與 Qt 6 撰寫,適用 Windows。

![模擬 STM32F746G-DISCO,並解析觸控晶片的 I2C](docs/images/simulator.png)

## 功能

- **模擬開發板**:直接載入 `.elf`、`.axf`、`.hex`、`.bin`,操作板上的螢幕、觸控、按鍵與 LED
- **邏輯分析儀**:在板子圖上把腳位接到 8 個通道,觀察波形並解析 UART、I2C、SPI、CAN、I2S、1-Wire
- **Keil µVision 除錯**:在 Keil 單步、設中斷點、看變數,模擬器同步顯示畫面與波形
- **診斷**:指出 HardFault 的位置、未開啟的周邊時脈等韌體問題
- **實體邏輯分析儀**:以獨立視窗使用常見的 24 MHz 8 通道 USB 分析儀,支援觸發、量測與存檔

| 開發板 | 核心 |
|---|---|
| Nucleo-F030R8 | Cortex-M0,48 MHz |
| STM32L476G-DISCO | Cortex-M4F,80 MHz |
| STM32F746G-DISCO | Cortex-M7F,216 MHz |

![實體邏輯分析儀視窗(圖中為示範波形)](docs/images/logic-analyzer.png)

## 快速開始

1. 安裝 **Visual Studio 2022**(使用 C++ 的桌面開發)與 **Qt 6.8.3 (msvc2022_64)**,Qt 裝在 `D:\Qt`。
2. 建置並執行:

       git clone https://github.com/rickchen0983/MCU-Simulator.git
       cd MCU-Simulator
       native\build_msvc.cmd
       build\native-msvc\mcusim-gui.exe

3. 按「執行」(F5),示範韌體的 LED 開始閃爍。

## 說明文件

| 文件 | 內容 |
|---|---|
| [環境安裝](docs/setup.md) | 需要的軟體與版本、安裝步驟、建置問題 |
| [操作教學](docs/tutorial.md) | 載入韌體、看波形、解析協定、Keil 除錯、實體邏輯分析儀、常見問題 |
| [技術說明](native/README.md) | 詳細功能、測試方法、與實體板的差異、程式結構 |
| [網頁版說明](docs/web.md) | 較早的瀏覽器版本 |

## 限制

- 模擬結果不能取代實體板測試:F746 的週期數是近似值,USB、乙太網路、SD 卡等周邊尚未支援。
- 實體邏輯分析儀的協定解析目前只以合成波形驗證過。

## 網頁版

較早的版本,只支援 STM32F030R8。用 Edge 或 Chrome 開啟 `index.html` 即可使用,說明見 [docs/web.md](docs/web.md)。

## 授權

Copyright © 2027 rickchen0983。**保留所有權利。** 未經書面同意,不得修改、散布或使用本專案的程式碼,詳見 [LICENSE](LICENSE)。

`native/third_party/fx2lafw` 為 sigrok 專案的韌體,依其原本的 GPL / LGPL 條款授權,不受上述限制。
