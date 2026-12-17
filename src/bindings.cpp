#include "bindings.h"

#include "qs/commands.h"
#include "qs/hyprland.h"
#include "qs/ipc.h"
#include "wm/hotkeys.h"
#include "wm/wm.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QMetaObject>
#include <QProcess>
#include <QRegularExpression>
#include <QVariant>

namespace winakase {

void setupBindings(wm::Hotkeys& hotkeys, wm::WindowManager& wm, const QString& omarchyPath,
                   std::function<QObject*()> shellRoot) {
  // tiling.lua: per-monitor workspaces 1-10 on the digit row.
  for (int ws = 1; ws <= 10; ws++) {
    const QString key = QStringLiteral("code:%1").arg(ws + 9);
    hotkeys.bind(QStringLiteral("SUPER + ") + key, QStringLiteral("Switch to workspace %1").arg(ws),
                 [&wm, ws] { wm.focusSlot(ws); });
    hotkeys.bind(QStringLiteral("SUPER + SHIFT + ") + key, QStringLiteral("Move window to workspace %1").arg(ws),
                 [&wm, ws] { wm.moveActiveToSlot(ws, true); });
    hotkeys.bind(QStringLiteral("SUPER + SHIFT + ALT + ") + key, QStringLiteral("Move window silently to workspace %1").arg(ws),
                 [&wm, ws] { wm.moveActiveToSlot(ws, false); });
  }
  hotkeys.bind(QStringLiteral("SUPER + TAB"), QStringLiteral("Next workspace"), [&wm] { wm.focusRelative(1); });
  hotkeys.bind(QStringLiteral("SUPER + SHIFT + TAB"), QStringLiteral("Previous workspace"), [&wm] { wm.focusRelative(-1); });
  hotkeys.bind(QStringLiteral("SUPER + CTRL + TAB"), QStringLiteral("Former workspace"), [&wm] { wm.focusPreviousOnMonitor(); });
  // tiling.lua's "SUPER + mouse:272" (move) and "SUPER + mouse:273" (resize).
  hotkeys.setMouseDrag({[&wm](bool resize, POINT at) { return wm.beginMouseDrag(resize, at); },
                        [&wm](POINT at) { wm.mouseDragMove(at); }, [&wm](POINT at) { wm.mouseDragEnd(at); }});
  // input.lua: follow_mouse = 1.
  hotkeys.setHover([&wm](POINT at) { wm.focusUnderPointer(at); });

  // Panel bindings straight from Omarchy's files.
  static const QRegularExpression panelBind(
      QStringLiteral(R"re(o\.bind\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*\{\s*panel\s*=\s*"([^"]+)"\s*\}\s*\))re"));
  const QDir dir(omarchyPath + QStringLiteral("/default/hypr/bindings"));
  int panels = 0;
  for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    const QString text = QString::fromUtf8(file.readAll());
    for (auto it = panelBind.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      const QString plugin = m.captured(3);
      const bool ok = hotkeys.bind(m.captured(1), m.captured(2), [shellRoot, plugin] {
        if (QObject* root = shellRoot()) {
          QMetaObject::invokeMethod(root, "toggle", Q_ARG(QVariant, plugin), Q_ARG(QVariant, QStringLiteral("{}")));
        }
      });
      panels += ok;
    }
  }
  // Menu bindings, o.bind("<chord>", "<description>", { menu = "<route>" }): what
  // `omarchy-menu toggle <route>` asks the shell for (Super + Space is the root menu).
  static const QRegularExpression menuBind(
      QStringLiteral(R"re(o\.bind\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*\{\s*menu\s*=\s*"([^"]+)"\s*\}\s*[,)])re"));
  for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    const QString text = QString::fromUtf8(file.readAll());
    for (auto it = menuBind.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      const QString payload = QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("menu"), m.captured(3)}}).toJson(QJsonDocument::Compact));
      panels += hotkeys.bind(m.captured(1), m.captured(2), [shellRoot, payload] {
        if (QObject* root = shellRoot())
          QMetaObject::invokeMethod(root, "toggle", Q_ARG(QVariant, QStringLiteral("omarchy.menu")), Q_ARG(QVariant, payload));
      });
    }
  }
  qInfo("bindings: %d panel and menu hotkeys from Omarchy's bindings", panels);

  // Dispatcher bindings, o.bind("<chord>", "<description>", hl.dsp.something(...)): the
  // ones our Hyprland dispatcher can run. Mouse bindings and the rest are left out.
  static const QRegularExpression dispatchBind(
      QStringLiteral(R"re(^\s*o\.bind\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*(hl\.dsp\..*)\)\s*$)re"),
      QRegularExpression::MultilineOption);
  int dispatchers = 0;
  if (auto* hyprland = qs::Hyprland::instance()) {
    for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
      QFile file(dir.filePath(name));
      if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
      const QString text = QString::fromUtf8(file.readAll());
      for (auto it = dispatchBind.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        auto action = hyprland->parseDispatch(m.captured(3));
        if (!action) continue;
        dispatchers += hotkeys.bind(m.captured(1), m.captured(2), std::move(action));
      }
    }
  }
  // tiling.lua binds these in a loop: SUPER + ALT + 1..5 switch to a group's window.
  if (auto* hyprland = qs::Hyprland::instance()) {
    for (int index = 1; index <= 5; index++) {
      auto action = hyprland->parseDispatch(QStringLiteral("hl.dsp.group.active({ index = %1 })").arg(index));
      if (action)
        dispatchers += hotkeys.bind(QStringLiteral("SUPER + ALT + code:%1").arg(index + 9), QStringLiteral("Switch to group window %1").arg(index),
                                    std::move(action));
    }
  }
  qInfo("bindings: %d window hotkeys from Omarchy's bindings", dispatchers);

  // Command bindings, o.bind("<chord>", "<description>", "<command line>"), for the
  // commands that have a Windows implementation; the others would only swallow the keys.
  static const QRegularExpression commandBind(
      QStringLiteral(R"re(o\.bind\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*"([^"]+)"\s*\))re"));
  int commands = 0;
  for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    const QString text = QString::fromUtf8(file.readAll());
    for (auto it = commandBind.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      const QStringList argv = QProcess::splitCommand(m.captured(3));
      QString program;
      QStringList args;
      // A script of ours, or a command the shell runs in-process.
      static const QStringList inProcess{QStringLiteral("omarchy-hyprland-workspace-layout-toggle")};
      if (argv.isEmpty() || (!qs::resolveScript(argv, program, args) && !inProcess.contains(argv.first()))) continue;
      commands += hotkeys.bind(m.captured(1), m.captured(2), [argv] { qs::launchDetached(argv); });
    }
  }
  // Omarchy's own launchers, o.bind(..., { omarchy = "browser" }) for omarchy-launch-browser,
  // and o.launch_terminal() for omarchy-launch-terminal: the ones with a Windows script.
  static const QRegularExpression launcherBind(
      QStringLiteral(R"re(o\.bind\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*(?:\{\s*omarchy\s*=\s*"([^"]+)"\s*\}|o\.launch_terminal\(\))\s*[,)])re"));
  for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    const QString text = QString::fromUtf8(file.readAll());
    for (auto it = launcherBind.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      const QString what = m.captured(3).isEmpty() ? QStringLiteral("terminal") : m.captured(3);
      const QStringList argv = QProcess::splitCommand(QStringLiteral("omarchy-launch-") + what);
      QString program;
      QStringList args;
      // A script of ours, or a launcher the shell runs in-process.
      static const QStringList inProcess{QStringLiteral("omarchy-launch-browser")};
      if (argv.isEmpty() || (!qs::resolveScript(argv, program, args) && !inProcess.contains(argv.first()))) continue;
      commands += hotkeys.bind(m.captured(1), m.captured(2), [argv] { qs::launchDetached(argv); });
    }
  }
  qInfo("bindings: %d command hotkeys with a Windows implementation", commands);

  // Shell calls, o.bind(..., { ipc = "<target>.<function>" }): Omarchy runs
  // `omarchy-shell <target> <function>`; here the hotkey calls the shell's IpcHandler.
  static const QRegularExpression ipcBind(
      QStringLiteral(R"re(o\.bind\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*\{\s*ipc\s*=\s*"([^"]+)\.([^".]+)"\s*\}\s*[,)])re"));
  int calls = 0;
  for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    const QString text = QString::fromUtf8(file.readAll());
    for (auto it = ipcBind.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      const QString target = m.captured(3), function = m.captured(4);
      calls += hotkeys.bind(m.captured(1), m.captured(2), [target, function] {
        if (!qs::IpcHandler::call(target, function)) qInfo("bindings: no shell handler for %s.%s", qPrintable(target), qPrintable(function));
      });
    }
  }
  qInfo("bindings: %d shell call hotkeys", calls);
}

} // namespace winakase
