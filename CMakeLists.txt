cmake_minimum_required(VERSION 3.24)
project(winakase-shell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick)

qt_standard_project_setup()

add_executable(winakase-shell
  src/main.cpp
  src/bindings.cpp src/bindings.h
  src/selftest.cpp src/selftest.h
  src/stage.cpp src/stage.h
  src/log.cpp src/log.h
  src/qs/register.cpp src/qs/register.h
  src/qs/core.cpp src/qs/core.h
  src/qs/windows.cpp src/qs/windows.h
  src/qs/appbar.cpp src/qs/appbar.h
  src/qs/io.cpp src/qs/io.h
  src/qs/commands.cpp src/qs/commands.h
  src/qs/hyprland.cpp src/qs/hyprland.h
  src/qs/tray.cpp src/qs/tray.h
  src/qs/apps.cpp src/qs/apps.h
  src/qs/audio.cpp src/qs/audio.h
  src/qs/networking.cpp src/qs/networking.h
  src/qs/notifications.cpp src/qs/notifications.h
  src/qs/wintoasts.cpp src/qs/wintoasts.h
  src/wm/wm.cpp src/wm/wm.h
  src/wm/dwindle.cpp src/wm/dwindle.h src/wm/scrolling.cpp src/wm/scrolling.h src/wm/tiler.h src/wm/groupbar.cpp src/wm/groupbar.h src/wm/border.cpp src/wm/border.h src/wm/cloak.cpp src/wm/cloak.h
  src/wm/hotkeys.cpp src/wm/hotkeys.h
)

target_compile_definitions(winakase-shell PRIVATE
  WINAKASE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
  NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
)
target_include_directories(winakase-shell PRIVATE src)
target_link_libraries(winakase-shell PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick shell32 user32 dwmapi ole32 propsys version wlanapi iphlpapi windowsapp)
