# 示範韌體的編譯與測試

說明 STM32F746G-DISCO 觸控畫線、STM32L476G-DISCO 玻璃 LCD 這兩份示範韌體怎麼編譯,以及怎麼確認結果正確。

韌體直接寫暫存器,沒有使用 HAL、TouchGFX 或 CubeMX,也沒有 Keil 或 CubeIDE 專案檔。編譯只需要一個 Python 腳本和 Arm GCC。每個暫存器參考哪份官方文件,見[示範韌體的暫存器與官方文件](registers.md)。

- [需要的軟體](#需要的軟體)
- [快速步驟](#快速步驟)
- [原始碼在哪裡](#原始碼在哪裡)
- [編譯時做了什麼](#編譯時做了什麼)
- [不用 Python,自己下指令](#不用-python自己下指令)
- [在模擬器測試](#在模擬器測試)
- [自動測試](#自動測試)
- [更新「示範韌體」按鈕的內容](#更新示範韌體按鈕的內容)
- [常見問題](#常見問題)

## 需要的軟體

| 軟體 | 使用的版本 | 用途 |
|---|---|---|
| Python | 3.11 | 執行編譯腳本與測試 |
| Arm GCC | 11.3.rel1,隨 STM32CubeIDE 1.13.2 附上 | 把 C 編譯成 ARM 機器碼 |
| 模擬器 | 先依[環境安裝](setup.md#3-以-qt-creator-開啟與建置)建置 | 執行韌體 |

腳本會自動尋找 STM32CubeIDE 裡的 GCC。使用其他 Arm GCC 時,先指定它的位置:

    $env:ARM_GCC = 'C:\完整路徑\arm-none-eabi-gcc.exe'

## 快速步驟

以下指令都在專案的最上層資料夾(有 `README.md` 的那一層)以 PowerShell 執行。

1. 修改 `MCUSimulator\firmware\demo_f746.c`。
2. 編譯:

       python MCUSimulator\tools\build_fw.py

   成功時印出兩個檔案的路徑:

       build\demo_l476.elf
       build\demo_f746.elf

   有錯誤時會印出哪個檔案的第幾行。
3. 開啟模擬器,把 `build\demo_f746.elf` 拖進視窗,按「執行」(F5)。

## 原始碼在哪裡

都在 `MCUSimulator/firmware/`:

| 檔案 | 內容 |
|---|---|
| [`demo_f746.c`](../MCUSimulator/firmware/demo_f746.c) | F746 觸控畫線。從檔案最下面的 `main()` 開始看 |
| [`demo_l476.c`](../MCUSimulator/firmware/demo_l476.c) | L476 玻璃 LCD、搖桿、陀螺儀 |
| [`common/board.h`](../MCUSimulator/firmware/common/board.h) | 共用的腳位設定、SysTick、序列埠 |
| [`common/font5x7.h`](../MCUSimulator/firmware/common/font5x7.h) | F746 螢幕的字型 |
| [`common/glassfont.h`](../MCUSimulator/firmware/common/glassfont.h) | L476 玻璃 LCD 的字型 |
| [`common/startup_v7.c`](../MCUSimulator/firmware/common/startup_v7.c) | 開機後最先執行的程式與中斷向量表 |
| [`common/stm32f746.ld`](../MCUSimulator/firmware/common/stm32f746.ld)、[`stm32l476.ld`](../MCUSimulator/firmware/common/stm32l476.ld) | 連結檔:決定程式與變數放在哪個位址 |

Nucleo-F030R8 的示範在 [`firmware/demo/main.c`](../firmware/demo/main.c),以 `python tools\build.py` 編譯。

## 編譯時做了什麼

[`build_fw.py`](../MCUSimulator/tools/build_fw.py) 只是呼叫一次 GCC,由它完成編譯與連結:

    demo_f746.c ───┐ 編譯
    startup_v7.c ──┴──────→ 機器碼 ──┐ 連結
    stm32f746.ld(位址規則)─────────┴──────→ demo_f746.elf

- **編譯**:把 C 程式變成 ARM 指令。這時還不知道變數在哪個位址。
- **連結**:依 `.ld` 的規則,決定每個函式與變數的位址,再填進用到它們的地方。framebuffer `fb` 的位址就是在這一步決定的。

使用的參數:

| 參數 | 意思 |
|---|---|
| `-mcpu=cortex-m7` | 產生 Cortex-M7 的指令(L476 是 `cortex-m4`) |
| `-mfpu=fpv5-sp-d16 -mfloat-abi=hard` | 使用硬體浮點運算(L476 是 `fpv4-sp-d16`) |
| `-mthumb` | 使用 Thumb 指令集,Cortex-M 只支援這種 |
| `-O2` | 最佳化 |
| `-g` | 加入除錯資訊,模擬器與 Keil 才能對應到原始碼 |
| `-DSTM32F746` | 定義巨集,讓 `board.h` 選擇 F746 的 GPIO 位址 |
| `-I…` | 到哪裡找 `.h` 檔 |
| `-T…\stm32f746.ld` | 使用這個連結檔 |
| `-nostartfiles` | 不使用 GCC 內建的啟動程式,改用 `startup_v7.c` |
| `--specs=nano.specs` | 使用較小的 C 函式庫 |
| `-ffunction-sections -fdata-sections -Wl,--gc-sections` | 移除沒有用到的函式與變數 |
| `-Wall -Wextra` | 開啟警告 |

## 不用 Python,自己下指令

腳本等同於以下指令,可以整段貼到 PowerShell。第一行尋找 STM32CubeIDE 裡的 GCC;CubeIDE 不在 `C:\ST` 時,直接填入 `arm-none-eabi-gcc.exe` 的完整路徑。

```powershell
$gcc = (Get-ChildItem 'C:\ST\STM32CubeIDE*\STM32CubeIDE\plugins\*gnu-tools-for-stm32*\tools\bin\arm-none-eabi-gcc.exe' | Select-Object -Last 1).FullName
New-Item -ItemType Directory -Force build | Out-Null
& $gcc -mcpu=cortex-m7 -mfpu=fpv5-sp-d16 -mfloat-abi=hard -mthumb -O2 -g `
    -Wall -Wextra -ffunction-sections -fdata-sections -DSTM32F746 `
    -IMCUSimulator/firmware -IMCUSimulator/firmware/common `
    MCUSimulator/firmware/common/startup_v7.c MCUSimulator/firmware/demo_f746.c `
    -o build/demo_f746.elf -TMCUSimulator/firmware/common/stm32f746.ld `
    -nostartfiles --specs=nano.specs '-Wl,--gc-sections' '-Wl,--no-warn-rwx-segments' -lm
```

查看 `fb` 實際被放在哪個位址(接著上面執行):

```powershell
& ($gcc -replace 'gcc.exe$', 'nm.exe') build/demo_f746.elf | Select-String ' fb$'
```

應該看到 `20010000 b fb`。

## 在模擬器測試

### 用視窗

載入 `build\demo_f746.elf` 並執行,逐項確認:

| 操作 | 應該看到 |
|---|---|
| 執行 | 螢幕出現標題與右側六個色塊,LD1 閃爍 |
| 在螢幕上拖曳 | 沿著滑鼠畫出黃線 |
| 按右側色塊,再拖曳 | 換成該顏色 |
| 按藍色按鍵 | 清除畫面 |
| 調整 A0 的電壓 | 下方的數字與綠色長條跟著改變 |
| 看序列埠 | 每 500 ms 一行 `t=… adc=… touch=…` |

### 用命令列

不開視窗也能測試觸控。以下在 1 秒時按下 (100,100),再拖到 (300,180) 後放開,並把螢幕存成圖片:

```powershell
build\qt\mcusim.exe build\demo_f746.elf --time 2s --touch 100,100@1s --touch 300,180@1100ms --touch off@1200ms --shot build\screen.bmp
```

序列埠的輸出:

    STM32F746G-DISCO demo
    TOUCH ID=81
    t=500 adc=0 touch=-1,-1
    t=1000 adc=0 touch=100,100
    t=1500 adc=0 touch=-1,180

`TOUCH ID=81` 表示讀到了觸控晶片;`touch` 的第一個數字是 -1 時,表示手指已離開。開啟 `build\screen.bmp` 應該看到一條黃色斜線。

其他選項見[操作教學的命令列](tutorial.md#8-命令列)。

## 自動測試

修改韌體或模擬器後執行:

```powershell
python tools\build.py
python MCUSimulator\tests\run_v7.py
```

第一行編譯測試會用到的 F030 韌體。`run_v7.py` 會重新編譯示範韌體,再自動檢查:

| 檢查 | 方法 |
|---|---|
| CPU 指令 | 同一份 C 程式在電腦與模擬器各跑一次,輸出必須逐字相同 |
| 序列埠、I2C、SPI、PWM | 匯出腳位波形,由另一段程式解讀,與韌體的設定和輸出比對 |
| 觸控畫線 | 模擬選紅色並畫一條線,檢查螢幕上指定的點是不是紅色 |
| 板子判斷 | 載入韌體時是否選到正確的開發板 |

每一項印出 `ok` 或 `FAIL`。這個測試另外需要電腦版的 `gcc`(MinGW),沒有時先執行:

```powershell
$env:PATH = 'D:\Qt\Tools\mingw1310_64\bin;' + $env:PATH
```

畫面的配色、文字或時序是刻意修改時,測試可能出現 `FAIL`,要一併更新 `run_v7.py` 裡預期的結果。

## 更新「示範韌體」按鈕的內容

模擬器的「示範韌體」按鈕使用內建的檔案,不會自動使用 `build\` 裡的新檔案。要更新時:

1. 關閉模擬器。
2. 複製新的檔案:

   ```powershell
   Copy-Item build\demo_f746.elf, build\demo_l476.elf MCUSimulator\gui\
   ```

3. 在 Qt Creator 重新建置(Ctrl+B)。

## 常見問題

| 現象 | 處理 |
|---|---|
| 找不到 `arm-none-eabi-gcc` | 安裝 STM32CubeIDE,或設定 `ARM_GCC` |
| `framebuffer 必須完整放在 SRAM1/SRAM2` | `stm32f746.ld` 的 RAM 位址被改過,改回 `0x20010000`。原因見[暫存器說明](registers.md#framebuffer-可以放在哪裡) |
| 改了程式,但「示範韌體」按鈕還是舊的 | 依上一節更新,或直接載入 `build\demo_f746.elf` |
| 執行 `run_v7.py` 找不到 `demo.elf` | 先執行 `python tools\build.py` |

> 這兩份示範韌體目前只在模擬器上測試過,還沒有在實體板上驗證。
