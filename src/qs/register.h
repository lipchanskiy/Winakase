#pragma once

#include <QString>

class QQmlEngine;

namespace winakase::qs {

// Registers the Quickshell.* QML modules: C++ types plus QML stubs from `stubsDir`.
void registerModules(const QString& stubsDir, const QString& shellDir, const QString& home);

class Hyprland;
void registerHyprland(Hyprland* hyprland);
class SystemTray;
class Pipewire;
class Networking;
void registerNetworking(Networking* networking);
void registerAudio(Pipewire* pipewire);
void registerTray(SystemTray* tray);

} // namespace winakase::qs
