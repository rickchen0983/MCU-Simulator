# 資料夾說明

[回首頁](../README.md)

專案有兩個版本:**`MCUSimulator/` 是目前使用的 C++ / Qt 版**;`index.html`、`js/` 是較早的網頁版。

## 總覽

| 資料夾 | 用途 | 什麼時候會修改 |
|---|---|---|
| [`MCUSimulator/`](../MCUSimulator/) | C++ / Qt 版的全部程式,Qt Creator 專案也在這裡 | 開發主要都在這裡 |
| [`MCUSimulator/gui/`](../MCUSimulator/gui/) | 視窗畫面(`.ui`)與畫面的程式 | 改畫面、按鈕、波形顯示 |
| [`MCUSimulator/core/`](../MCUSimulator/core/) | 模擬核心:CPU、周邊、協定解碼 | 新增周邊或晶片、修正模擬行為 |
| [`MCUSimulator/cli/`](../MCUSimulator/cli/) | 命令列版 `mcusim.exe` | 增加命令列選項 |
| [`MCUSimulator/keil/`](../MCUSimulator/keil/) | Keil µVision 的除錯驅動 | 修改 Keil 除錯功能 |
| [`MCUSimulator/firmware/`](../MCUSimulator/firmware/) | L476、F746 示範韌體的原始碼 | 修改示範韌體 |
| [`MCUSimulator/tests/`](../MCUSimulator/tests/) | C++ 版的自動測試 | 新增功能後補測試 |
| [`MCUSimulator/tools/`](../MCUSimulator/tools/) | 編譯韌體、產生晶片資料的工具 | 很少 |
| [`MCUSimulator/third_party/`](../MCUSimulator/third_party/) | 別人寫的元件(實體邏輯分析儀的韌體) | 不要修改 |
| [`docs/`](../docs/) | 說明文件與圖片 | 更新說明 |
| [`firmware/`](../firmware/) | F030 示範韌體的原始碼,兩個版本共用 | 修改示範韌體 |
| [`tools/`](../tools/) | 編譯 F030 示範與測試韌體的工具 | 很少 |
| [`js/`](../js/) | 網頁版的程式 | 網頁版已停止開發 |
| [`tests/`](../tests/) | 網頁版的測試;其中的測試韌體 C++ 版也會使用 | 很少 |
| `build/` | 建置產生的檔案。不在 GitHub 上,刪除後可以重新建置 | 不要修改 |

## MCUSimulator/

| 檔案 | 用途 |
|---|---|
| `MCUSimulator.pro` | **專案檔**,以 Qt Creator 開啟,列出所有 `.cpp`、`.h`、`.ui` |
| `CMakeLists.txt` | 命令列版、自動測試與 Visual Studio 建置使用;新增檔案時也要加到這裡 |
| `CMakePresets.json` | Qt 與編譯器的路徑;Qt 不在 `D:\Qt` 時修改 |
| `build_msvc.cmd` | 改以 Visual Studio 建置的指令碼(選用) |

### MCUSimulator/gui/ — 視窗

`.ui` 是畫面配置,以 Qt Designer 編輯;同名的 `.cpp` 是按下之後的動作。

| 檔案 | 用途 |
|---|---|
| `main.cpp` | 程式進入點 |
| `mainwindow` `.ui` `.h` `.cpp` | 主視窗:工具列、序列埠、CPU、類比輸入、診斷 |
| `wavepanel` `.ui` `.h` `.cpp` | 波形工具列與協定設定,主視窗與實體 LA 視窗共用 |
| `framespanel` `.ui` `.h` `.cpp` | 協定解析清單與搜尋,兩個視窗共用 |
| `lawindow` `.ui` `.h` `.cpp` | 實體 LA 視窗:擷取、觸發、量測、存檔 |
| `pinuse` `.h` `.cpp` | 判斷腳位被設定成什麼用途,以及各用途的顏色 |
| `boardview` `.h` `.cpp` | 繪製板子圖,處理滑鼠接線、按鍵與觸控 |
| `boards` `.h` `.cpp` | 每塊板子的腳位、LED、按鍵位置 |
| `logicview` `.h` `.cpp` | 繪製波形、游標與解碼結果 |
| `simulator` `.h` `.cpp` | 在背景執行模擬核心,供畫面使用 |
| `realla` `.h` `.cpp` | 以 USB 控制實體邏輯分析儀 |
| `keilserver` `.h` `.cpp` | 接收 Keil 驅動的要求 |
| `demo*.elf` | 內建的示範韌體 |

### MCUSimulator/core/ — 模擬核心

不使用 Qt,視窗版與命令列版共用。

| 檔案 | 用途 |
|---|---|
| `cpu` `.h` `.cpp` | Cortex-M 處理器:執行指令、中斷與例外 |
| `cpu_v7.cpp` | Cortex-M4F / M7F 專屬的指令與浮點運算 |
| `machine` `.h` `.cpp` | 整顆 MCU:記憶體、匯流排、時間、中斷點 |
| `periph` `.h` `.cpp` | F030 使用的周邊:GPIO、UART、計時器、ADC 等 |
| `periph_stm32` `.h` `.cpp` | L476 / F746 的周邊:SPI、I2C、DMA、RTC 等 |
| `stm32f030` `.h` `.cpp` | 組裝 STM32F030 |
| `stm32big` `.h` `.cpp` | 組裝 STM32L476 與 STM32F746 |
| `sdcard` `.h` `.cpp` | microSD 卡與 SDMMC 周邊;把資料夾做成 FAT32 卡片 |
| `devices` `.h` `.cpp` | 板上的其他晶片,例如觸控、陀螺儀、Flash |
| `boards.cpp` | 支援的開發板清單 |
| `loader` `.h` `.cpp` | 讀取 `.elf`、`.axf`、`.hex`、`.bin` |
| `trace` `.h` `.cpp` | 記錄腳位波形、解碼 UART / I2C / SPI 等協定、量測 |
| `gen/` | 由工具產生的晶片資料,不要手動編輯 |

### MCUSimulator/keil/ — Keil 除錯驅動

| 檔案 | 用途 |
|---|---|
| `driver.cpp` | 驅動本體,編譯成 `mcusim_keil.dll` |
| `agdi.h` | Keil 除錯介面的宣告 |
| `protocol.h` | 驅動與模擬器之間的通訊格式 |
| `build.cmd` | 編譯驅動(需要 Visual Studio) |
| `install.ps1` | 在 Keil 加入或移除「MCU 模擬器」 |

### MCUSimulator/tests/ — 測試

| 檔案 | 用途 |
|---|---|
| `gui_test.cpp` | 自動操作視窗並檢查結果 |
| `run_tests.py` | 模擬核心與 F030 |
| `run_v7.py`、`fw/` | Cortex-M4F / M7F 與 L476、F746 |
| `st_examples.py` | 以 ST 官方範例驗證周邊 |
| `keil_test.cpp` | 不開啟 Keil 測試除錯驅動 |
| `bench.c` | 測量模擬速度 |

### 其他

| 檔案 | 用途 |
|---|---|
| `MCUSimulator/firmware/demo_l476.c`、`demo_f746.c` | 兩塊板子的示範韌體 |
| `MCUSimulator/firmware/common/` | 啟動程式、連結設定、暫存器定義、字型 |
| `MCUSimulator/tools/build_fw.py` | 編譯 L476、F746 韌體,說明見 [firmware.md](firmware.md) |
| `MCUSimulator/tools/gen_chips.py` | 由 STM32CubeMX 的資料產生 `core/gen/` |
| `MCUSimulator/third_party/fx2lafw/` | sigrok 的分析儀韌體與授權條款 |

## 想修改某個功能時

| 想做的事 | 要看的檔案 |
|---|---|
| 調整按鈕位置、文字 | `MCUSimulator/gui/*.ui` |
| 改變按鈕的動作 | 與 `.ui` 同名的 `.cpp` |
| 改板子圖或腳位位置 | `MCUSimulator/gui/boards.cpp` |
| 改腳位的顏色、用途名稱 | `MCUSimulator/gui/pinuse.cpp` |
| 改波形的顏色或畫法 | `MCUSimulator/gui/logicview.cpp` |
| SD 卡的行為 | `MCUSimulator/core/sdcard.cpp`;選單在 `MCUSimulator/gui/mainwindow.cpp` |
| 新增協定解碼 | `MCUSimulator/core/trace.cpp`、`MCUSimulator/gui/wavepanel.cpp` |
| 周邊的行為與實體板不同 | `MCUSimulator/core/periph.cpp`(F030)或 `periph_stm32.cpp` |
| 修改示範韌體 | `firmware/demo/`、`MCUSimulator/firmware/`;改完需重新編譯 |
