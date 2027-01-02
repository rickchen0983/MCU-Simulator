# MCU 模擬器的 Qt 專案檔。以 Qt Creator 開啟,按 Ctrl+B 建置、Ctrl+R 執行。
# 產生的程式:build/qt/mcusim-gui.exe

QT       += widgets network
CONFIG   += c++20
CONFIG   += object_parallel_to_source    # core 與 gui 都有 boards.cpp,編譯結果要分開放
TEMPLATE  = app
TARGET    = mcusim-gui
DESTDIR   = $$PWD/../build/qt

INCLUDEPATH += core gui
LIBS        += -lwinusb -lsetupapi

# Debug 也要最佳化,否則模擬速度跟不上實際時間
QMAKE_CXXFLAGS_DEBUG += -O2

# ---- 畫面(以 Qt Designer 編輯)----
FORMS += \
    gui/framespanel.ui \
    gui/lawindow.ui \
    gui/mainwindow.ui \
    gui/wavepanel.ui

# ---- 視窗程式 ----
SOURCES += \
    gui/boards.cpp \
    gui/boardview.cpp \
    gui/framespanel.cpp \
    gui/keilserver.cpp \
    gui/lawindow.cpp \
    gui/logicview.cpp \
    gui/main.cpp \
    gui/mainwindow.cpp \
    gui/pinuse.cpp \
    gui/realla.cpp \
    gui/simulator.cpp \
    gui/wavepanel.cpp

HEADERS += \
    gui/boards.h \
    gui/boardview.h \
    gui/framespanel.h \
    gui/keilserver.h \
    gui/lawindow.h \
    gui/logicview.h \
    gui/mainwindow.h \
    gui/pinuse.h \
    gui/realla.h \
    gui/simulator.h \
    gui/wavepanel.h

# ---- 模擬核心 ----
SOURCES += \
    core/boards.cpp \
    core/cpu.cpp \
    core/cpu_v7.cpp \
    core/devices.cpp \
    core/loader.cpp \
    core/machine.cpp \
    core/periph.cpp \
    core/periph_stm32.cpp \
    core/sdcard.cpp \
    core/stm32big.cpp \
    core/stm32f030.cpp \
    core/trace.cpp

HEADERS += \
    core/cpu.h \
    core/devices.h \
    core/loader.h \
    core/machine.h \
    core/periph.h \
    core/periph_stm32.h \
    core/sdcard.h \
    core/stm32big.h \
    core/stm32f030.h \
    core/trace.h

# ---- 內建的示範韌體 ----
RESOURCES += gui/demo.qrc

# ---- 建置後:複製實體邏輯分析儀的韌體與 Qt 的 DLL ----
CONFIG += file_copies
COPIES += lafirmware
lafirmware.files = third_party/fx2lafw/fx2lafw-cypress-fx2.fw
lafirmware.path  = $$DESTDIR

QMAKE_POST_LINK = $$shell_path($$[QT_INSTALL_BINS]/windeployqt.exe) --no-translations --no-system-d3d-compiler --no-opengl-sw $$shell_path($$DESTDIR/$${TARGET}.exe)
