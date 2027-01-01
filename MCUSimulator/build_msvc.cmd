@echo off
rem 以 Visual Studio 2022 建置(Qt 版使用的編譯器)
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cmake -S "%~dp0." -B "%~dp0..\build\native-msvc" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl -DCMAKE_PREFIX_PATH=D:/Qt/6.8.3/msvc2022_64 >nul || exit /b 1
cmake --build "%~dp0..\build\native-msvc"
