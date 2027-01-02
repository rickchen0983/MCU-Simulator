# MCU 模擬器(C++ / Qt 版)

上一層目錄的網頁版保留不變,並作為 Cortex-M0 部分的比對基準。

| 開發板 | 核心 | 板上可操作的部分 |
|---|---|---|
| Nucleo-F030R8 | Cortex-M0,48 MHz | 按鍵、LED |
| STM32L476G-DISCO | Cortex-M4F,80 MHz | 段式 LCD、五向搖桿、兩顆 LED、陀螺儀等 SPI/I2C 裝置 |
| STM32F746G-DISCO | Cortex-M7F,216 MHz | 480×272 螢幕(按住左鍵即為觸摸)、按鍵、LED、SDRAM、microSD 卡 |

載入韌體時會自動判斷板子並切換,也可從工具列選擇。「示範韌體」會載入目前板子的示範程式,原始碼在 `firmware/`。

## 邏輯分析儀

- 點板子上的腳位 → 接到下一個空通道;或從通道拖曳到腳位。共 8 個通道。
- 開啟時沒有接線;每塊板子各自記住接線,切換板子時跟著更換。
- 右鍵點腳位:指定通道、拔除、設定外部輸入為 0 / 1 / 浮接。
- 波形:滾輪縮放、拖曳平移;點一下放游標 A,Shift+點一下放游標 B,會吸附到最近的邊緣。
- 「暫停顯示」凍結波形與解析清單,韌體與記錄繼續;凍結時仍可縮放、平移、點選清單,「繼續顯示」或「跟隨最新」回到最新。
- 接到 UART 腳位時自動依韌體的鮑率解碼;以 GPIO 模擬的 UART 可右鍵手動指定鮑率。
- **I2C / SPI 解析**:波形工具列的「協定解析」選 I2C 或 SPI,再指定各訊號的通道(會先依韌體的腳位設定自動填好)。SPI 可設定模式 0~3、4~16 位元、MSB/LSB 先;CS 可不接,此時以停頓分段。結果顯示在波形最下方(S = 起始、Sr = 重複起始、P = 停止),右側「協定解析」分頁列出最近 2000 筆,點一下跳到波形位置,Ctrl+C 複製。I2C 位址為 7 位元。
- **實體 LA**:工具列的「實體 LA…」開啟獨立視窗(或以 `mcusim-gui --la` 單獨開啟,不啟動模擬器),按「開始擷取」(F5),即時顯示接在 USB 上的 Cypress FX2 邏輯分析儀(`04B4:8613`,常見的 24 MHz 8CH 機型),協定解析、量測與匯出方式相同。通道編號同機殼標示 CH1~CH8。需先用 Zadig 安裝 WinUSB 驅動;不可與 PulseView 同時使用。取樣率 1~24 MHz,建議為訊號頻率的 10 倍。韌體為 sigrok fx2lafw(GPL,見 `third_party/fx2lafw`),每次插上時載入 RAM,不改寫裝置。記錄達 1200 萬個邊緣時自動停止。實體與模擬波形目前分開顯示,不能對齊比較。關閉主視窗會一併關閉實體 LA 視窗。
  - **觸發**:指定通道與邊緣,可設定保留觸發前、觸發後的時間;橘色虛線為觸發點。
  - **量測**分頁:各通道的頻率、週期、duty、脈寬範圍;放好 A、B 游標時只量其中一段。
  - **儲存 / 開啟**:`.mcula` 檔保留全部通道,可重新開啟並解析。
  - 視窗下方顯示 LA 所在的 USB 孔、驅動與韌體狀態,並列出電腦上的 COM port。
- **CAN / I2S / 1-Wire**:CAN 為傳統訊框(標準、擴充、遠端;檢查 CRC、ACK 與位元填充),不支援 CAN FD;I2S 支援標準與靠左對齊、16/24/32 位元;1-Wire 為標準速度。CAN 須接收發器的邏輯端,不可接 CANH/CANL。
- **搜尋**:「協定解析」清單上方輸入文字,搜尋全部解析結果(不只清單中的 2000 筆)。
- 可匯出 VCD(PulseView / GTKWave 可開啟)或 CSV。

- 沒有拉到排針的訊號(例如 L476 的虛擬序列埠 PD5、陀螺儀 SPI2)列在「板上訊號」,同樣可以接探針。

波形包含 GPIO、計時器 PWM、UART、SPI 與 I2C 的每個邊緣,時間由 CPU 週期換算,沒有取樣率限制;但不含真實電路的上升時間、雜訊與 Flash 等待週期。

## 建置與執行

以 Qt Creator 開啟 `MCUSimulator\MCUSimulator.pro` 建置,步驟見[環境安裝](../docs/setup.md#3-以-qt-creator-開啟與建置)。命令列版 `mcusim.exe` 由 `CMakeLists.txt` 建置。產生的程式:

    build\qt\mcusim-gui.exe [韌體]
    build\qt\mcusim.exe MCUSimulator\gui\demo.elf --decode PA2:115200 --probe PA5,PA6 --vcd out.vcd
    build\qt\mcusim.exe MCUSimulator\gui\demo_f746.elf --time 2s --touch 100,100@1s --shot screen.bmp

圖形介面手動選過開發板後固定使用該板,韌體看起來不符時只提醒;未選過時依韌體自動切換。

命令列版未指定 `--board` 時自動判斷;`--touch`、`--shot`、`--sd` 只適用於 F746。

### microSD 卡 (F746)

工具列「SD 卡」選擇要插入的內容(兩種來源擇一),執行中也可以插卡與退卡:

- **資料夾**:自動製作含有其中所有檔案的 FAT32 卡片(SDHC,至少 64 MB;內容上限 1 GB)。支援長檔名與中文檔名。
- **映像檔**:整張卡的 `.img`,上限 2 GB。

韌體寫入的資料只留在模擬器內,不會改動原資料夾或映像檔;需要時以「將目前內容存成映像檔…」匯出。命令列版:

    build\qt\mcusim.exe 韌體.axf --sd 資料夾 --sd-save 結果.img
    build\qt\mcusim.exe 韌體.axf --sd 卡片.img@2s --sd off@5s

模擬 SDMMC1 的 1/4 位元匯流排、輪詢、中斷與 DMA(周邊流量控制)。命令時序、時脈上限、腳位設定與匯流排寬度錯誤會列在診斷訊息。連續寫入 POWER、CLKCR、CMD、DCTRL 太快時,與實體晶片相同,第二次寫入會被忽略,並提出警告。不模擬 SDIO 裝置、UHS 模式與 SPI 模式的 SD 卡。

也可以用 Visual Studio 2022 與 Qt 6.8.3 msvc2022_64 建置:執行 `MCUSimulator\build_msvc.cmd`,輸出在 `build\native-msvc`。F746 示範韌體以 MinGW 建置的版本執行較快。找不到 Qt 時只建置命令列版。

## 在 Keil µVision 除錯

模擬器可當成 Keil 的除錯器:在 Keil 單步、設中斷點、看變數,模擬器視窗同步顯示板子畫面與波形。

安裝(先關閉 Keil;會先備份 `TOOLS.INI`,加上 `-Remove` 可移除):

    MCUSimulator\keil\build.cmd
    pwsh -File MCUSimulator\keil\install.ps1

使用:Options for Target → Debug → 右側 Use 選「MCU 模擬器」→ 按 Ctrl+F5。模擬器會自動開啟,並依專案的晶片型號(STM32F030、L476、F746)選擇板子。Flash → Download 也可使用,Utilities 分頁需選同一個工具或 Use Debug Driver。

- Output 分頁的執行檔名稱不可加 `.hex`,否則 Keil 載入的是沒有除錯資訊的 HEX 檔,看不到 C 原始碼與變數。
- Keil 免費版 (MDK-Lite) 有程式大小限制,超過時顯示 `error 120` 並拒絕載入 AXF;非商業用途可改用 MDK 5.37 以上的 Community 授權。多個 Keil 版本以 `install.ps1 -Keil 資料夾` 分別安裝驅動。
- 以外部 GCC 編譯的專案,執行檔名稱填 `名稱.axf`。
- 專案若勾選 Update Target before Debugging,改用 ST-Link 除錯時會直接燒錄實體板。
- 單步時不進入中斷;執行 (F5) 時中斷正常。
- 不支援條件中斷點(可用次數或存取中斷點)、Trace、程式碼涵蓋率。
- Keil 連線期間,模擬器視窗的執行與單步停用,請在 Keil 操作。
- 按下除錯時優先開啟 `build\qt` 的模擬器,沒有時才用 `build\native-msvc` 的。
- DLL 位於 `build\native-msvc`;移動專案資料夾後要重新執行 `install.ps1`。記錄檔在 `%TEMP%\mcusim_keil.log`。

## 測試

    python tools\build.py                                                  (編譯測試韌體)
    python MCUSimulator\tests\run_tests.py                                       (核心與波形)
    python MCUSimulator\tools\build_fw.py                                         (編譯 L476 / F746 示範韌體)
    python MCUSimulator\tests\run_v7.py                                          (L476 / F746:指令集、波形、自動判斷)
    python MCUSimulator\tests\st_examples.py                                     (ST 官方範例 36 項,需要 STM32Cube 套件)
    set PATH=D:\Qt\6.8.3\mingw_64\bin;%PATH%
    build\qt\gui_test.exe build                                            (介面,截圖存到 build;加 --la 測試實體分析儀)
    MCUSimulator\keil\build.cmd test
    cd build\native-msvc & keil_test.exe mcusim_keil.dll ..\..\MCUSimulator\gui\demo_l476.elf STM32L476VGTx gyro      (Keil 驅動,不需要開啟 Keil)

## 與實體板的差異

- F746 的週期數是近似值(沒有模擬雙發與快取),不適合拿來量程式執行時間。
- F746 的韌體若持續滿載運算,會慢於即時:約 50–130 MIPS;連續 ADC+DMA 約 15 MIPS。會進入休眠或等待中斷的韌體可即時執行。
- 未支援,使用時會在「診斷」列出:USB、乙太網路、CAN、音訊(SAI/I2S/DFSDM)、LPTIM、WWDG、計時器輸入擷取與編碼器模式、SPI/I2C 從模式、SPI CRC。
- MPU 設定不會生效;Stop / Standby 視同一般休眠;感測器讀值固定;QSPI 腳位沒有波形。
- 浮點運算只支援預設的捨入模式。

## 修改畫面

視窗的配置以 Qt Designer 編輯,程式碼只負責按下之後的動作:

| 畫面檔 | 內容 | 對應的程式 |
|---|---|---|
| `gui/mainwindow.ui` | 主視窗 | `gui/mainwindow.cpp` |
| `gui/wavepanel.ui` | 波形工具列與協定設定 | `gui/wavepanel.cpp` |
| `gui/framespanel.ui` | 協定解析清單與搜尋 | `gui/framespanel.cpp` |
| `gui/lawindow.ui` | 實體 LA 視窗 | `gui/lawindow.cpp` |

在 Qt Creator 點兩下 `.ui` 檔即可編輯,修改後重新建置。

- 程式以 `objectName`(例如 `runButton`)找到元件;改名或刪除元件時,程式也要一起修改。
- 下拉選單的項目順序與 `.cpp` 開頭的數值表對應;增減項目時兩邊都要改。
- 板子圖與波形是自行繪製的元件(`BoardView`、`LogicView`),在 Designer 中顯示為空白區域。它們的內容要在 `gui/boardview.cpp`、`gui/logicview.cpp` 修改。

## 程式結構

見[資料夾說明](../docs/structure.md)。
