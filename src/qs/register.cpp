#include "register.h"

#include "bluetooth.h"
#include "media.h"
#include "power.h"

#include "core.h"
#include "hyprland.h"
#include "io.h"
#include "ipc.h"
#include "audio.h"
#include "networking.h"
#include "notifications.h"
#include "scriptmodel.h"
#include "variants.h"
#include "tray.h"
#include "windows.h"

#include <QDir>
#include <QFileInfo>
#include <QQmlEngine>
#include <QtQml/qqml.h>

namespace winakase::qs {
namespace {

constexpr int kMajor = 0;
constexpr int kMinor = 2;

QString gStubs;

void qmlType(const char* uri, const char* name) {
  const QString file = gStubs + QLatin1Char('/') + QString::fromLatin1(uri) + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".qml");
  if (!QFileInfo::exists(file)) {
    qWarning("missing stub %s", qPrintable(file));
    return;
  }
  qmlRegisterType(QUrl::fromLocalFile(file), uri, kMajor, kMinor, name);
}

void qmlSingleton(const char* uri, const char* name) {
  const QString file = gStubs + QLatin1Char('/') + QString::fromLatin1(uri) + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".qml");
  if (!QFileInfo::exists(file)) {
    qWarning("missing stub %s", qPrintable(file));
    return;
  }
  qmlRegisterSingletonType(QUrl::fromLocalFile(file), uri, kMajor, kMinor, name);
}

template <typename T>
void enumType(const char* uri, const char* name) {
  qmlRegisterUncreatableType<T>(uri, kMajor, kMinor, name, QStringLiteral("enum"));
}

} // namespace

void registerModules(const QString& stubsDir, const QString& shellDir, const QString& home) {
  gStubs = stubsDir;

  // --- Quickshell ---
  const char* core = "Quickshell";
  auto* global = new QuickshellGlobal(shellDir, home);
  qmlRegisterSingletonInstance(core, kMajor, kMinor, "Quickshell", global);
  qmlRegisterUncreatableType<ShellScreen>(core, kMajor, kMinor, "ShellScreen", QStringLiteral("from Quickshell.screens"));
  qmlRegisterType<Region>(core, kMajor, kMinor, "Region");
  enumType<RegionShape>(core, "RegionShape");
  enumType<Intersection>(core, "Intersection");
  enumType<ExclusionMode>(core, "ExclusionMode");
  qmlRegisterType<PanelWindow>(core, kMajor, kMinor, "PanelWindow");
  qmlRegisterType<PopupWindow>(core, kMajor, kMinor, "PopupWindow");
  qmlRegisterType<FloatingWindow>(core, kMajor, kMinor, "FloatingWindow");
  qmlRegisterUncreatableType<PopupAnchor>(core, kMajor, kMinor, "PopupAnchor", QStringLiteral("grouped"));
  qmlRegisterUncreatableType<QsWindowAttached>(core, kMajor, kMinor, "QsWindow", QStringLiteral("attached"));
  qmlRegisterType<TransformWatcher>(core, kMajor, kMinor, "TransformWatcher");
  qmlRegisterType<ScriptModel>(core, kMajor, kMinor, "ScriptModel");
  qmlRegisterType<Variants>(core, kMajor, kMinor, "Variants");
  for (auto* name : {"Scope", "ShellRoot", "Singleton", "LazyLoader", "PersistentProperties",
                     "QsMenuOpener", "Edges", "PopupAdjustment", "QsMenuButtonType"}) {
    qmlType(core, name);
  }

  // --- Quickshell.Io ---
  const char* io = "Quickshell.Io";
  qmlRegisterUncreatableType<DataStreamParser>(io, kMajor, kMinor, "DataStreamParser", QStringLiteral("abstract"));
  qmlRegisterType<StdioCollector>(io, kMajor, kMinor, "StdioCollector");
  qmlRegisterType<SplitParser>(io, kMajor, kMinor, "SplitParser");
  qmlRegisterType<Process>(io, kMajor, kMinor, "Process");
  qmlRegisterType<FileView>(io, kMajor, kMinor, "FileViewInternal");
  qmlType(io, "FileView");
  qmlRegisterType<IpcHandler>(io, kMajor, kMinor, "IpcHandler");
  for (auto* name : {"Socket", "SocketServer", "JsonAdapter", "JsonObject"}) qmlType(io, name);

  // --- Quickshell.Wayland ---
  const char* wl = "Quickshell.Wayland";
  qmlRegisterUncreatableType<WlrLayershell>(wl, kMajor, kMinor, "WlrLayershell", QStringLiteral("attached"));
  enumType<WlrLayer>(wl, "WlrLayer");
  enumType<WlrKeyboardFocus>(wl, "WlrKeyboardFocus");
  for (auto* name : {"WlSessionLock", "WlSessionLockSurface", "ScreencopyView", "IdleMonitor", "IdleInhibitor"}) {
    qmlType(wl, name);
  }
  qmlSingleton(wl, "ToplevelManager");

  // --- Quickshell.Hyprland ---
  qmlType("Quickshell.Hyprland", "HyprlandFocusGrab");
  qmlType("Quickshell.Hyprland", "GlobalShortcut");
  qmlRegisterUncreatableType<HyprlandWindow>("Quickshell.Hyprland", kMajor, kMinor, "HyprlandWindow", QStringLiteral("attached"));

  // --- Services (stubs: the Windows backends are the real work) ---
  qmlType("Quickshell.Services.Pipewire", "PwObjectTracker");
  qmlType("Quickshell.Services.UPower", "UPowerDeviceState");
  qmlType("Quickshell.Services.UPower", "PowerProfile");
  qmlType("Quickshell.Services.Mpris", "MprisPlaybackState");
  qmlRegisterType<NotificationServer>("Quickshell.Services.Notifications", kMajor, kMinor, "NotificationServer");
  qmlRegisterUncreatableType<Notification>("Quickshell.Services.Notifications", kMajor, kMinor, "Notification", QStringLiteral("from NotificationServer"));
  qmlRegisterUncreatableType<NotificationAction>("Quickshell.Services.Notifications", kMajor, kMinor, "NotificationAction", QStringLiteral("from Notification"));
  qmlType("Quickshell.Services.Notifications", "NotificationUrgency");
  qmlType("Quickshell.Services.Pam", "PamContext");
  qmlType("Quickshell.Services.Pam", "PamResult");
  qmlType("Quickshell.Services.Polkit", "PolkitAgent");
  for (auto* name : {"NetworkConnectivity", "WifiSecurityType", "NetworkBackendType", "DeviceType", "ConnectionFailReason"}) {
    qmlType("Quickshell.Networking", name);
  }
}

} // namespace winakase::qs

namespace winakase::qs {

void registerNetworking(Networking* networking) {
  const char* uri = "Quickshell.Networking";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "Networking", networking);
  qmlRegisterUncreatableType<NetworkDevice>(uri, kMajor, kMinor, "NetworkDevice", QStringLiteral("from Networking"));
  qmlRegisterUncreatableType<WifiNetwork>(uri, kMajor, kMinor, "WifiNetwork", QStringLiteral("from NetworkDevice"));
}

void registerAudio(Pipewire* pipewire) {
  const char* uri = "Quickshell.Services.Pipewire";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "Pipewire", pipewire);
  qmlRegisterUncreatableType<PwNode>(uri, kMajor, kMinor, "PwNode", QStringLiteral("from Pipewire"));
  qmlRegisterUncreatableType<PwNodeAudio>(uri, kMajor, kMinor, "PwNodeAudio", QStringLiteral("from PwNode"));
  qmlRegisterType<PwNodePeakMonitor>(uri, kMajor, kMinor, "PwNodePeakMonitor");
}

void registerPower(UPower* power, PowerProfiles* profiles) {
  const char* uri = "Quickshell.Services.UPower";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "UPower", power);
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "PowerProfiles", profiles);
  qmlRegisterUncreatableType<UPowerDevice>(uri, kMajor, kMinor, "UPowerDevice", QStringLiteral("from UPower"));
}

void registerBluetooth(Bluetooth* bluetooth) {
  const char* uri = "Quickshell.Bluetooth";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "Bluetooth", bluetooth);
  qmlRegisterUncreatableType<BluetoothAdapter>(uri, kMajor, kMinor, "BluetoothAdapter", QStringLiteral("from Bluetooth"));
  qmlRegisterUncreatableType<BluetoothDevice>(uri, kMajor, kMinor, "BluetoothDevice", QStringLiteral("from Bluetooth"));
}

void registerMedia(Mpris* mpris) {
  const char* uri = "Quickshell.Services.Mpris";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "Mpris", mpris);
  qmlRegisterUncreatableType<MprisPlayer>(uri, kMajor, kMinor, "MprisPlayer", QStringLiteral("from Mpris"));
}

void registerTray(SystemTray* tray) {
  const char* uri = "Quickshell.Services.SystemTray";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "SystemTray", tray);
  qmlRegisterUncreatableType<SystemTrayItem>(uri, kMajor, kMinor, "SystemTrayItem", QStringLiteral("from SystemTray"));
  enumType<TrayStatus>(uri, "Status");
  enumType<TrayCategory>(uri, "Category");
}

void registerHyprland(Hyprland* hyprland) {
  const char* uri = "Quickshell.Hyprland";
  qmlRegisterSingletonInstance(uri, kMajor, kMinor, "Hyprland", hyprland);
  qmlRegisterUncreatableType<ObjectList>(uri, kMajor, kMinor, "ObjectModel", QStringLiteral("from Hyprland"));
  qmlRegisterUncreatableType<HyprMonitor>(uri, kMajor, kMinor, "HyprlandMonitor", QStringLiteral("from Hyprland"));
  qmlRegisterUncreatableType<HyprWorkspace>(uri, kMajor, kMinor, "HyprlandWorkspace", QStringLiteral("from Hyprland"));
  qmlRegisterUncreatableType<HyprToplevel>(uri, kMajor, kMinor, "HyprlandToplevel", QStringLiteral("from Hyprland"));
}

} // namespace winakase::qs
