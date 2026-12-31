cmake_minimum_required(VERSION 3.24)
project(winakase-shell VERSION 0.1.0 LANGUAGES CXX)

# The release pipeline sets it from the tag (v1.2.3 -> 1.2.3).
set(WINAKASE_VERSION "${PROJECT_VERSION}" CACHE STRING "Winakase version")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml QmlPrivate Quick)

qt_standard_project_setup()

add_executable(winakase-shell
  src/main.cpp
  src/paths.cpp src/paths.h
  src/bindings.cpp src/bindings.h
  src/bridge.cpp src/bridge.h src/bridge_protocol.h
  src/clicommands.cpp src/clicommands.h src/userkeys.cpp src/userkeys.h src/record.cpp src/record.h src/webcam.cpp src/webcam.h
  src/gitoffer.cpp src/welcome.cpp src/welcome.h src/gitoffer.h src/git_bash.h
  src/selftest.cpp src/selftest.h
  src/stage.cpp src/stage.h src/unpacking.cpp src/unpacking.h src/parallel.h src/webp.cpp
  src/log.cpp src/log.h
  src/qs/register.cpp src/qs/register.h
  src/qs/core.cpp src/qs/core.h
  src/qs/windows.cpp src/qs/windows.h src/qs/keyboard.cpp src/qs/keyboard.h
  src/qs/appbar.cpp src/qs/appbar.h
  src/qs/io.cpp src/qs/io.h
  src/qs/scriptmodel.cpp src/qs/variants.cpp src/qs/scriptmodel.h
  src/qs/ipc.cpp src/qs/ipc.h
  src/qs/commands.cpp src/qs/commands.h
  src/qs/hyprland.cpp src/qs/hyprland.h
  src/qs/tray.cpp src/qs/tray.h
  src/qs/clipboard.cpp src/qs/clipboard.h src/qs/awake.cpp src/qs/awake.h src/qs/screensaver.cpp src/qs/screensaver.h src/qs/battery.cpp src/qs/battery.h src/qs/themeapps.cpp src/qs/themeapps.h src/qs/fonts.cpp src/qs/fonts.h src/jsonc.cpp src/jsonc.h
  src/qs/capture.cpp src/qs/capture.h src/qs/qr.cpp src/qs/qr.h src/qs/timers.cpp src/qs/timers.h
  src/wm/zoom.cpp src/wm/zoom.h
  src/qs/apps.cpp src/qs/apps.h
  src/qs/audio.cpp src/qs/audio.h src/qs/media.cpp src/qs/media.h src/qs/power.cpp src/qs/power.h src/qs/display.cpp src/qs/display.h src/qs/dictation.cpp src/qs/dictation.h src/qs/menustate.cpp src/qs/menustate.h src/qs/arrange.cpp src/qs/arrange.h src/qs/bluetooth.cpp src/qs/bluetooth.h
  src/qs/plugins.cpp src/qs/plugins.h
  src/qs/networking.cpp src/qs/networking.h
  src/qs/notifications.cpp src/qs/notifications.h
  src/qs/wintoasts.cpp src/qs/wintoasts.h
  src/wm/wm.cpp src/wm/wm.h src/wm/monitors.cpp src/wm/monitors.h src/wm/motion.cpp src/wm/rules.cpp src/wm/rules.h src/lua.cpp src/lua.h
  src/wm/dwindle.cpp src/wm/dwindle.h src/wm/scrolling.cpp src/wm/scrolling.h src/wm/tiler.h src/wm/groupbar.cpp src/wm/groupbar.h src/wm/border.cpp src/wm/border.h src/wm/cloak.cpp src/wm/cloak.h
  src/wm/hotkeys.cpp src/wm/hotkeys.h
)

target_compile_definitions(winakase-shell PRIVATE
  WINAKASE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
  WINAKASE_VERSION="${WINAKASE_VERSION}"
  NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
)
target_include_directories(winakase-shell PRIVATE src)
set_source_files_properties(src/webp.cpp PROPERTIES COMPILE_DEFINITIONS QT_STATICPLUGIN)
# Release builds are GUI programs: started at sign-in or from Start, no console window.
# Development keeps the console (Ctrl+C stops the shell and restores the windows).
option(WINAKASE_GUI "Build without a console window" OFF)
if(WINAKASE_GUI)
  set_target_properties(winakase-shell PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# The command line, `winakase`: a console program beside the shell, without Qt and with
# the runtime in it, as it starts for every command.
add_executable(winakase src/cli/main.cpp src/cli/own.h src/cli/network.cpp src/cli/qr.cpp src/cli/speedtest.cpp src/cli/tools.cpp src/own_commands.h src/bridge_protocol.h src/git_bash.h)
target_compile_definitions(winakase PRIVATE WINAKASE_VERSION="${WINAKASE_VERSION}" WINAKASE_SOURCE_DIR="${CMAKE_SOURCE_DIR}" NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
set_target_properties(winakase PROPERTIES AUTOMOC OFF MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# What Windows starts as its screensaver: copied to a place that stays (qs/screensaver.cpp).
add_executable(winakase-screensaver WIN32 src/scr/main.cpp)
target_compile_definitions(winakase-screensaver PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
set_target_properties(winakase-screensaver PROPERTIES AUTOMOC OFF MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(winakase-screensaver PRIVATE user32)

target_link_libraries(winakase PRIVATE advapi32 shell32 ws2_32 iphlpapi wlanapi winhttp bcrypt winmm)

target_link_libraries(winakase-shell PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::QmlPrivate Qt6::Quick shell32 shlwapi shcore d3d11 psapi user32 dwmapi ole32 propsys version wlanapi iphlpapi windowsapp advapi32 magnification
  mfplat mfreadwrite mf mfuuid strmiids dxgi winmm windowscodecs setupapi powrprof dxva2 wbemuuid oleaut32 bthprops cfgmgr32 ksuser msimg32)
