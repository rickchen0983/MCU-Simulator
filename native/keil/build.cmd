@echo off
rem 建置 Keil 驅動 (32 位元 DLL),放在模擬器旁邊。Keil 執行除錯時檔案會被鎖住,請先關閉 Keil。
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
set OUT=%~dp0..\..\build\native-msvc
if not exist "%OUT%\keil" mkdir "%OUT%\keil"
cl /nologo /std:c++20 /utf-8 /O2 /MT /W4 /EHsc /LD /Fo"%OUT%\keil\\" "%~dp0driver.cpp" /Fe"%OUT%\mcusim_keil.dll" /link /IMPLIB:"%OUT%\keil\mcusim_keil.lib" user32.lib || exit /b 1
if "%~1"=="test" cl /nologo /std:c++20 /utf-8 /O2 /MT /W4 /EHsc /Fo"%OUT%\keil\\" "%~dp0..\tests\keil_test.cpp" /Fe"%OUT%\keil_test.exe" /link user32.lib || exit /b 1
