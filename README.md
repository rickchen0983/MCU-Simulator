# MCU 模擬器

在電腦上執行並除錯 STM32 韌體,不需要實體板。以 C++20 與 Qt 6 撰寫,適用 Windows。

![模擬 STM32F746G-DISCO,並解析觸控晶片的 I2C](docs/images/simulator.png)

## 功能

- **模擬開發板**:直接載入 `.elf`、`.axf`、`.hex`、`.bin`,操作板上的螢幕、觸控、按鍵與 LED
- **microSD 卡**:在 F746G-DISCO 插入虛擬的 SD 卡,內容由您指定的資料夾或映像檔決定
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

1. 安裝 **Qt 6.8.3 (MinGW 64-bit)** 與 **Qt Creator**,裝在 `D:\Qt`,步驟見[環境安裝](docs/setup.md)。
2. 下載原始碼:

       git clone https://github.com/rickchen0983/MCU-Simulator.git

3. 以 Qt Creator 開啟專案檔 **`MCUSimulator/MCUSimulator.pro`**,勾選 **Qt 6.8.3 MinGW 64-bit**,按 Configure Project。
4. 按 Ctrl+B 建置、Ctrl+R 執行。
5. 在模擬器按「執行」(F5),示範韌體的 LED 開始閃爍。

## 資料夾

| 資料夾 | 用途 |
|---|---|
| [`MCUSimulator/`](MCUSimulator/) | **目前使用的 C++ / Qt 版**,專案檔在這裡 |
| [`MCUSimulator/gui/`](MCUSimulator/gui/) | 視窗畫面(`.ui`,以 Qt Designer 編輯)與畫面的程式 |
| [`MCUSimulator/core/`](MCUSimulator/core/) | 模擬核心:CPU、周邊、協定解碼 |
| [`MCUSimulator/cli/`](MCUSimulator/cli/) | 命令列版 |
| [`MCUSimulator/keil/`](MCUSimulator/keil/) | Keil µVision 除錯驅動 |
| [`MCUSimulator/firmware/`](MCUSimulator/firmware/) | L476、F746 示範韌體的原始碼 |
| [`MCUSimulator/tests/`](MCUSimulator/tests/) | C++ 版的自動測試 |
| [`MCUSimulator/tools/`](MCUSimulator/tools/) | 編譯韌體、產生晶片資料的工具 |
| [`MCUSimulator/third_party/`](MCUSimulator/third_party/) | 實體邏輯分析儀的韌體(sigrok,GPL) |
| [`docs/`](docs/) | 說明文件與圖片 |
| [`firmware/`](firmware/) | F030 示範韌體的原始碼 |
| [`tools/`](tools/) | 編譯 F030 韌體的工具 |
| [`js/`](js/) | 較早的網頁版程式 |
| [`tests/`](tests/) | 網頁版的測試,以及共用的測試韌體 |

每個檔案的用途,以及修改某個功能時要看哪裡,見[資料夾說明](docs/structure.md)。

## 說明文件

| 文件 | 內容 |
|---|---|
| [環境安裝](docs/setup.md) | 需要的軟體與版本、安裝步驟、建置問題 |
| [操作教學](docs/tutorial.md) | 載入韌體、看波形、解析協定、Keil 除錯、實體邏輯分析儀、常見問題 |
| [示範韌體的編譯與測試](docs/firmware.md) | 韌體原始碼在哪裡、怎麼編譯、怎麼確認結果 |
| [示範韌體的暫存器與官方文件](docs/registers.md) | 每個暫存器在 ST 手冊的章節、填入的值代表什麼 |
| [資料夾說明](docs/structure.md) | 每個資料夾與檔案的用途、修改功能時要看哪裡 |
| [技術說明](MCUSimulator/README.md) | 詳細功能、測試方法、與實體板的差異、程式結構 |
| [網頁版說明](docs/web.md) | 較早的瀏覽器版本 |

## 限制

- 模擬結果不能取代實體板測試:F746 的週期數是近似值,USB、乙太網路等周邊尚未支援。
- 實體邏輯分析儀的協定解析目前只以合成波形驗證過。

## 網頁版

較早的版本,只支援 STM32F030R8。用 Edge 或 Chrome 開啟 `index.html` 即可使用,說明見 [docs/web.md](docs/web.md)。

## 授權

Copyright © 2027 rickchen0983。**保留所有權利。** 未經書面同意,不得修改、散布或使用本專案的程式碼,詳見 [LICENSE](LICENSE)。

`MCUSimulator/third_party/fx2lafw` 為 sigrok 專案的韌體,依其原本的 GPL / LGPL 條款授權,不受上述限制。
