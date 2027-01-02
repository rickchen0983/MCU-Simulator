cmake_minimum_required(VERSION 3.21)
project(MCUSimulator CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# 實測 -O2 比 -O3 快約一成(直譯器主迴圈)
if(NOT MSVC)
  set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
endif()

# 模擬核心:不依賴 Qt,命令列與圖形介面共用
add_library(mcusim_core STATIC
  core/cpu.cpp
  core/cpu_v7.cpp
  core/periph.cpp
  core/machine.cpp
  core/periph_stm32.cpp
  core/devices.cpp
  core/sdcard.cpp
  core/stm32f030.cpp
  core/stm32big.cpp
  core/boards.cpp
  core/loader.cpp
  core/trace.cpp
)
target_include_directories(mcusim_core PUBLIC core)
if(MSVC)
  target_compile_options(mcusim_core PUBLIC /utf-8 /W4)
else()
  target_compile_options(mcusim_core PUBLIC -Wall -Wextra)
endif()

add_executable(mcusim cli/main.cpp)
target_link_libraries(mcusim PRIVATE mcusim_core)
if(MINGW)
  target_link_options(mcusim PRIVATE -static)
endif()

# 圖形介面:找不到 Qt 時略過,只建置命令列版
find_package(Qt6 6.5 QUIET COMPONENTS Widgets Network Test)
if(Qt6_FOUND)
  qt_standard_project_setup()
  add_library(mcusim_gui STATIC
    # 以 Qt Designer 編輯的畫面
    gui/mainwindow.ui
    gui/wavepanel.ui
    gui/framespanel.ui
    gui/lawindow.ui
    # 程式
    gui/simulator.h gui/simulator.cpp
    gui/boards.h gui/boards.cpp
    gui/boardview.h gui/boardview.cpp
    gui/pinuse.h gui/pinuse.cpp
    gui/logicview.h gui/logicview.cpp
    gui/mainwindow.h gui/mainwindow.cpp
    gui/keilserver.h gui/keilserver.cpp
    gui/realla.h gui/realla.cpp
    gui/wavepanel.h gui/wavepanel.cpp
    gui/framespanel.h gui/framespanel.cpp
    gui/lawindow.h gui/lawindow.cpp
  )
  target_include_directories(mcusim_gui PUBLIC gui)
  target_link_libraries(mcusim_gui PUBLIC mcusim_core Qt6::Widgets Qt6::Network)
  if(WIN32)
    target_link_libraries(mcusim_gui PUBLIC winusb setupapi)
  endif()
  configure_file(third_party/fx2lafw/fx2lafw-cypress-fx2.fw ${CMAKE_BINARY_DIR}/fx2lafw-cypress-fx2.fw COPYONLY)      # 實體 LA 的韌體
  qt_add_executable(mcusim-gui WIN32 gui/main.cpp)
  qt_add_resources(mcusim-gui res PREFIX / BASE gui FILES gui/demo.elf gui/demo_l476.elf gui/demo_f746.elf)
  target_link_libraries(mcusim-gui PRIVATE mcusim_gui)
  add_custom_command(TARGET mcusim-gui POST_BUILD COMMAND Qt6::windeployqt --no-translations --no-system-d3d-compiler --no-opengl-sw $<IF:$<BOOL:${MSVC}>,--no-compiler-runtime,--compiler-runtime> $<TARGET_FILE:mcusim-gui> >NUL)
  qt_add_executable(gui_test tests/gui_test.cpp)
  qt_add_resources(gui_test res_test PREFIX / BASE gui FILES gui/demo.elf gui/demo_l476.elf gui/demo_f746.elf)
  target_link_libraries(gui_test PRIVATE mcusim_gui Qt6::Test)
  target_compile_definitions(gui_test PRIVATE SRC_DIR="${CMAKE_SOURCE_DIR}")
else()
  message(STATUS "找不到 Qt6,略過圖形介面")
endif()
