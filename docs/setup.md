# 環境安裝

[回首頁](../README.md)|[操作教學](tutorial.md)

## 需要安裝什麼

「測試過的版本」是開發時實際使用的版本,照著裝最不會出問題;其他版本沒有測試過。

| 軟體 | 測試過的版本 | 什麼時候需要 |
|---|---|---|
| Windows | Windows 11 家用版 64 位元(組建 26100) | 必要 |
| Qt | 6.8.3,**MinGW 64-bit** | 必要 |
| Qt Creator | 21.0.1 | 必要(編輯畫面、程式與建置) |
| MinGW 編譯器 | 13.1.0(由 Qt 安裝) | 必要 |
| CMake、Ninja | 3.30.5、1.12.1(由 Qt 安裝) | 必要 |
| Git | 2.48.1 | 下載與更新原始碼 |
| Visual Studio Community 2022 | 17.14(MSVC 14.44、Windows SDK 10.0.26100) | 在 Keil 除錯(編譯驅動) |
| PowerShell 7 | 7.1.3 | 在 Keil 除錯(執行安裝指令碼) |
| Keil MDK | 5.43a | 在 Keil 除錯 |
| Zadig | 2.4.721(隨 PulseView 0.4.2 附上) | 使用實體邏輯分析儀 |
| Python | 3.11.0 | 重新編譯示範韌體、執行測試 |
| Arm GCC | 11.3.rel1(隨 STM32CubeIDE 1.13.2 附上) | 重新編譯示範韌體、執行測試 |
| playwright(Python 套件) | 1.53.0 | 只有網頁版的介面測試 |

依用途選擇:

- **只用模擬器**:步驟 1~3。不需要 Visual Studio
- **加上 Keil 除錯**:再做步驟 4~5
- **加上實體邏輯分析儀**:再做步驟 6

## 1. Qt 與 Qt Creator

擇一即可,下載約 480 MB。

**方法 A:官方安裝程式**

1. 從 [Qt 官網](https://www.qt.io/download-qt-installer-oss)下載線上安裝程式,需要註冊免費的 Qt 帳號。
2. 安裝位置填 `D:\Qt`。
3. 選擇自訂安裝,勾選:
   - Qt 6.8.3 底下的 **MinGW 64-bit**
   - 工具中的 **Qt Creator**、**MinGW 13.1.0 64-bit**、**CMake**、**Ninja**

**方法 B:以 Python 安裝(不需要 Qt 帳號)**

    python -m pip install aqtinstall
    python -m aqt install-qt windows desktop 6.8.3 win64_mingw -O D:\Qt
    python -m aqt install-tool windows desktop tools_qtcreator_gui qt.tools.qtcreator_gui -O D:\Qt
    python -m aqt install-tool windows desktop tools_mingw1310 qt.tools.win64_mingw1310 -O D:\Qt
    python -m aqt install-tool windows desktop tools_cmake qt.tools.cmake -O D:\Qt
    python -m aqt install-tool windows desktop tools_ninja qt.tools.ninja -O D:\Qt

Qt Creator 在 `D:\Qt\Tools\QtCreator\bin\qtcreator.exe`。Qt 裝在其他位置時,請修改 `MCUSimulator\CMakePresets.json` 中的路徑,路徑使用 `/`。

## 2. 下載原始碼

    git clone https://github.com/rickchen0983/MCU-Simulator.git

## 3. 以 Qt Creator 開啟與建置

專案檔是 **`MCUSimulator\MCUSimulator.pro`**。

1. 開啟 Qt Creator,選「檔案 → 開啟檔案或專案」,選擇 `MCUSimulator\MCUSimulator.pro`。
2. 出現 Configure Project 時,勾選 **Qt 6.8.3 MinGW 64-bit**,按 **Configure Project**。只有第一次需要。
3. 按 **Ctrl+B** 建置,按 **Ctrl+R** 執行。

![在 Qt Creator 開啟專案](images/qtcreator.png)

| 想做的事 | 做法 |
|---|---|
| 編輯畫面 | 展開左側專案樹的「表單 → gui」,點兩下 `.ui` 檔 |
| 編輯程式 | 展開「源碼」,點兩下 `.cpp` 檔 |
| 新增檔案 | 在專案樹上按右鍵選「加入新檔案」,會自動加進 `.pro`;再同樣加到 `CMakeLists.txt`(命令列建置與測試使用) |

產生的程式在 `build\qt\mcusim-gui.exe`,所需的 DLL 會自動放在旁邊。各資料夾的用途見[資料夾說明](structure.md)。

也可以不開啟 Qt Creator,在 `MCUSimulator` 資料夾以命令列建置:

    D:\Qt\Tools\CMake_64\bin\cmake.exe --preset qt-mingw
    D:\Qt\Tools\CMake_64\bin\cmake.exe --build --preset qt-mingw

## 4. Visual Studio 2022(選用)

只有編譯 Keil 除錯驅動時需要:Keil 要求 32 位元的 DLL,上面的 MinGW 只能產生 64 位元程式。

1. 從 [Visual Studio 官網](https://visualstudio.microsoft.com/zh-hant/vs/older-downloads/)下載 Community 2022。
2. 安裝時勾選工作負載「**使用 C++ 的桌面開發**」,並確認已勾選 **MSVC v143 x64/x86 建置工具** 與 **Windows 11 SDK**。

指令碼預設 Visual Studio 裝在 `C:\Program Files\Microsoft Visual Studio\2022\Community`。使用其他版本或位置時,請修改 `MCUSimulator\keil\build.cmd` 中 `call` 開頭那一行的路徑。

## 5. Keil 除錯(選用)

1. 安裝 [Keil MDK](https://www.keil.com/download/product/)。非商業用途可申請免費的 Community 授權,沒有程式大小限制;MDK-Lite 有大小限制,較大的專案會顯示 `error 120`。
2. 安裝 [PowerShell 7](https://learn.microsoft.com/powershell/scripting/install/installing-powershell-on-windows)。Windows 內建的 PowerShell 5.1 不能執行安裝指令碼。
3. **關閉 Keil**,執行:

       MCUSimulator\keil\build.cmd
       pwsh -File MCUSimulator\keil\install.ps1

   Keil 不在 `C:\Keil_v5` 時,加上 `-Keil 資料夾`,例如 `-Keil C:\Keil_v5_new`。

按下除錯時,Keil 會開啟 `build\qt` 中的模擬器,所以請先完成步驟 3。

指令碼會先備份 `TOOLS.INI` 再加入「MCU 模擬器」。要移除時執行 `pwsh -File MCUSimulator\keil\install.ps1 -Remove`。移動專案資料夾後需要重新執行一次安裝指令碼。

## 6. 實體邏輯分析儀(選用)

支援以 Cypress FX2 為基礎、USB 編號為 `04B4:8613` 的 24 MHz 8 通道機型。編號可在裝置管理員的「詳細資料 → 硬體識別碼」查看。

1. 從 [sigrok 下載頁](https://sigrok.org/wiki/Downloads)安裝 PulseView,它附有驅動工具 Zadig;也可以只從 [Zadig 官網](https://zadig.akeo.ie/)下載 Zadig。
2. 接上分析儀,開啟 Zadig。**不要**勾選 Options → List All Devices。
3. 從清單選擇分析儀,通常顯示為 `Unknown Device #1`。
4. 確認 USB ID 是 **`04B4` `8613`**,右側的驅動選 **WinUSB**,按 Install Driver。

> **USB ID 不符時不要安裝。** 選錯裝置會換掉它原本的驅動,可能讓滑鼠或鍵盤無法使用。

換到另一個 USB 孔時可能要重新安裝驅動,建議固定使用同一個孔。

## 7. 編譯示範韌體與執行測試(選用)

示範韌體已經內建,一般使用不需要這一步。

1. 安裝 Python 3.11,以及 [STM32CubeIDE](https://www.st.com/en/development-tools/stm32cubeide.html)(取用其中的 Arm GCC)。使用其他 Arm GCC 時,把環境變數 `ARM_GCC` 設為 `arm-none-eabi-gcc.exe` 的完整路徑。
2. 編譯:

       python tools\build.py
       python MCUSimulator\tools\build_fw.py

每個參數的意思、手動編譯與測試韌體的方法,見[示範韌體的編譯與測試](firmware.md)。模擬器的其他測試見 [MCUSimulator/README.md](../MCUSimulator/README.md#測試)。

## 建置時的問題

| 現象 | 處理 |
|---|---|
| Configure Project 顯示「No suitable kits found」 | Qt Creator 還不認得編譯器(以 aqtinstall 安裝時會這樣,官方安裝程式會自動登記)。到「偏好設定 → Kits」新增:Qt 版本選 `D:\Qt\6.8.3\mingw_64\bin\qmake.exe`,編譯器選 `D:\Qt\Tools\mingw1310_64\bin\g++.exe`。也可以改開 `MCUSimulator\CMakeLists.txt`,選「MCU 模擬器 (Qt 6.8.3 MinGW)」 |
| 執行後沒有出現視窗 | 開啟的是 `CMakeLists.txt` 時,執行目標預設為命令列版 `mcusim`,點左下角的電腦圖示改選 `mcusim-gui` |
| `cannot open output file mcusim-gui.exe` | 模擬器還開著,關閉後再建置 |
| 建置成功,但沒有 `mcusim-gui.exe` | 找不到 Qt,只建置了命令列版。修正路徑後刪除 `build\qt` 再建置 |
| `keil\build.cmd` 顯示找不到指定的路徑 | Visual Studio 不在預設位置,依步驟 4 修改路徑 |
| `keil\build.cmd` 無法寫入 DLL | 關閉 Keil 後再執行 |
