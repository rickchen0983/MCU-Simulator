# 環境安裝

[回首頁](../README.md)|[操作教學](tutorial.md)

## 需要安裝什麼

「測試過的版本」是開發時實際使用的版本,照著裝最不會出問題;其他版本沒有測試過。

| 軟體 | 測試過的版本 | 什麼時候需要 |
|---|---|---|
| Windows | Windows 11 家用版 64 位元(組建 26100) | 必要 |
| Visual Studio Community 2022 | 17.14(MSVC 14.44、Windows SDK 10.0.26100) | 必要 |
| Qt | 6.8.3,**msvc2022_64** | 必要 |
| Git | 2.48.1 | 下載與更新原始碼 |
| PowerShell 7 | 7.1.3 | 在 Keil 除錯(執行安裝指令碼) |
| Keil MDK | 5.43a | 在 Keil 除錯 |
| Zadig | 2.4.721(隨 PulseView 0.4.2 附上) | 使用實體邏輯分析儀 |
| Python | 3.11.0 | 重新編譯示範韌體、執行測試 |
| Arm GCC | 11.3.rel1(隨 STM32CubeIDE 1.13.2 附上) | 重新編譯示範韌體、執行測試 |
| playwright(Python 套件) | 1.53.0 | 只有網頁版的介面測試 |

CMake 3.31 與 Ninja 1.12 已包含在 Visual Studio 中,不必另外安裝。

依用途選擇:

- **只用模擬器**:步驟 1~4
- **加上 Keil 除錯**:再做步驟 5
- **加上實體邏輯分析儀**:再做步驟 6

## 1. Visual Studio 2022

1. 從 [Visual Studio 官網](https://visualstudio.microsoft.com/zh-hant/vs/older-downloads/)下載 Community 2022。
2. 安裝時勾選工作負載「**使用 C++ 的桌面開發**」。
3. 在右側確認已勾選 **MSVC v143 x64/x86 建置工具**、**Windows 11 SDK**、**適用於 Windows 的 C++ CMake 工具**。

建置指令碼預設 Visual Studio 裝在 `C:\Program Files\Microsoft Visual Studio\2022\Community`。使用 Professional / Enterprise 版或其他位置時,請修改 `native\build_msvc.cmd` 與 `native\keil\build.cmd` 中 `call` 開頭那一行的路徑。

## 2. Qt 6.8.3

擇一即可。

**方法 A:官方安裝程式**

1. 從 [Qt 官網](https://www.qt.io/download-qt-installer-oss)下載線上安裝程式,需要註冊免費的 Qt 帳號。
2. 安裝位置填 `D:\Qt`。
3. 選擇自訂安裝,勾選 **Qt 6.8.3** 底下的 **MSVC 2022 64-bit**。

**方法 B:以 Python 安裝(不需要 Qt 帳號)**

    python -m pip install aqtinstall
    python -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O D:\Qt

完成後應該有 `D:\Qt\6.8.3\msvc2022_64` 這個資料夾。裝在其他位置時,請修改 `native\build_msvc.cmd` 的 `CMAKE_PREFIX_PATH`,路徑使用 `/`。

> 必須是 **msvc2022_64**。MinGW 版的 Qt 不能與 Visual Studio 一起使用。

## 3. 下載原始碼

    git clone https://github.com/rickchen0983/MCU-Simulator.git
    cd MCU-Simulator

之後的指令都在這個資料夾執行。

## 4. 建置

    native\build_msvc.cmd

第一次約一分鐘,時間依電腦而異。完成後執行:

    build\native-msvc\mcusim-gui.exe

出現開發板的畫面就是成功。Qt 的 DLL 會自動複製到執行檔旁邊。

## 5. Keil 除錯(選用)

1. 安裝 [Keil MDK](https://www.keil.com/download/product/)。非商業用途可申請免費的 Community 授權,沒有程式大小限制;MDK-Lite 有大小限制,較大的專案會顯示 `error 120`。
2. 安裝 [PowerShell 7](https://learn.microsoft.com/powershell/scripting/install/installing-powershell-on-windows)。Windows 內建的 PowerShell 5.1 不能執行安裝指令碼。
3. **關閉 Keil**,執行:

       native\keil\build.cmd
       pwsh -File native\keil\install.ps1

   Keil 不在 `C:\Keil_v5` 時,加上 `-Keil 資料夾`,例如 `-Keil C:\Keil_v5_new`。

指令碼會先備份 `TOOLS.INI` 再加入「MCU 模擬器」。要移除時執行 `pwsh -File native\keil\install.ps1 -Remove`。移動專案資料夾後需要重新執行一次安裝指令碼。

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
       python native\tools\build_fw.py

測試指令見 [native/README.md](../native/README.md#測試)。

## 建置時的問題

| 現象 | 處理 |
|---|---|
| 系統找不到指定的路徑 | Visual Studio 不在預設位置,依步驟 1 修改路徑 |
| 建置成功,但沒有 `mcusim-gui.exe` | 找不到 Qt,只建置了命令列版。檢查 `D:\Qt\6.8.3\msvc2022_64` 是否存在;修正後刪除 `build\native-msvc` 再建置 |
| `LNK1104` 或無法寫入 `mcusim-gui.exe` | 模擬器還開著,關閉後再建置 |
| `keil\build.cmd` 無法寫入 DLL | 關閉 Keil 後再執行 |
| 執行時找不到 `VCRUNTIME140.dll` | 複製到沒有 Visual Studio 的電腦時會發生,需安裝 [Visual C++ 可轉散發套件 x64](https://aka.ms/vs/17/release/vc_redist.x64.exe) |
