#include "bindings.h"

#include "qs/commands.h"
#include "qs/hyprland.h"
#include "qs/ipc.h"
#include "wm/hotkeys.h"
#include "wm/zoom.h"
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

  // Bindings that run a command: written out, o.bind("<chord>", "<description>", "<line>"),
  // or short for one of Omarchy's (helpers.lua): { omarchy = "browser" }, { tui = "btop" },
  // o.bind_toggle(..., "bar"), o.launch_terminal(). A key is taken only when its command
  // runs here; the others would only swallow it.
  static const QRegularExpression commandBind(QStringLiteral(
      R"re(o\.(bind|bind_toggle)\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*(?:"([^"]+)"|(o\.launch_terminal\(\))|\{\s*(omarchy|tui|launch|audio|brightness)\s*=\s*"([^"]+)"(\s*,\s*focus\s*=\s*(?:true|"([^"]+)"))?\s*\})\s*[,)])re"));
  // Key names looked up for the keyboard's layout: Windows' virtual keys are by name.
  static const QRegularExpression keyLookup(QStringLiteral(R"re("\s*\.\.\s*keyboard\.key\("(\w+)"\))re"));
  int commands = 0, missing = 0;
  QStringList without;
  for (const auto& name : dir.entryList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    QString text = QString::fromUtf8(file.readAll()).replace(keyLookup, QStringLiteral("\\1\""));
    // The same through a variable: local slash = keyboard.key("SLASH").
    static const QRegularExpression keyVariable(QStringLiteral(R"re(\blocal\s+(\w+)\s*=\s*keyboard\.key\("(\w+)"\))re"));
    for (auto it = keyVariable.globalMatch(QString(text)); it.hasNext();) {
      const auto m = it.next();
      text.replace(QRegularExpression(QStringLiteral(R"re("\s*\.\.\s*%1\b)re").arg(m.captured(1))), m.captured(2) + QLatin1Char('"'));
    }
    for (auto it = commandBind.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      const QString kind = m.captured(6), value = m.captured(7);
      QString line = m.captured(4);
      if (m.captured(1) == QLatin1String("bind_toggle")) line = QStringLiteral("omarchy-toggle-") + line;
      else if (!m.captured(5).isEmpty()) line = QStringLiteral("omarchy-launch-terminal");
      else if (kind == QLatin1String("omarchy")) line = QStringLiteral("omarchy-launch-") + value;
      else if (kind == QLatin1String("audio")) line = QStringLiteral("omarchy-audio-output-volume ") + value;
      else if (kind == QLatin1String("brightness")) line = QStringLiteral("omarchy-brightness-display ") + (value == QLatin1String("raise") ? QStringLiteral("+5%") : QStringLiteral("5%-"));
      else if (kind == QLatin1String("tui")) line = (m.captured(8).isEmpty() ? QStringLiteral("omarchy-launch-tui ") : QStringLiteral("omarchy-launch-or-focus-tui ")) + value;
      const bool app = kind == QLatin1String("launch") || line == QLatin1String("omarchy-launch-1password");
      QStringList argv = app ? qs::launchLine(kind == QLatin1String("launch") ? value : QStringLiteral("1password"), m.captured(9)) : QProcess::splitCommand(line);
      // An app Windows has no version of (omawrite) leaves its key free.
      if (!qs::canRun(argv) || (app && !qs::knownOffer(argv.last()))) {
        missing++;
        without << (argv.value(0) == QLatin1String("omarchy-launch-app") ? value : argv.value(0));
        continue;
      }
      if (line.contains(QLatin1String("||")) || line.contains(QLatin1String("&&")) || line.contains(QLatin1Char('|')))
        argv = {QStringLiteral("bash"), QStringLiteral("-c"), line};
      commands += hotkeys.bind(m.captured(2), m.captured(3), [argv] { qs::launchDetached(qs::orOffer(argv)); });
    }
  }
  qInfo("bindings: %d command hotkeys, %d more whose command doesn't run on Windows: %s", commands, missing, qPrintable(without.join(QLatin1Char(' '))));

  // clipboard.lua: the app's own Ctrl shortcuts under Super; a terminal's have Shift too.
  hotkeys.bindOnce(QStringLiteral("SUPER + A"), QStringLiteral("Select all"), [&hotkeys] { hotkeys.editKey('A', false); });
  hotkeys.bindOnce(QStringLiteral("SUPER + C"), QStringLiteral("Universal copy"), [&hotkeys] { hotkeys.editKey('C', true); });
  hotkeys.bindOnce(QStringLiteral("SUPER + V"), QStringLiteral("Universal paste"), [&hotkeys] { hotkeys.paste(); });
  hotkeys.bindOnce(QStringLiteral("SUPER + X"), QStringLiteral("Universal cut"), [&hotkeys] { hotkeys.editKey('X', false); });

  // utilities.lua binds these to functions of its own (cursor.zoom_factor).
  hotkeys.bind(QStringLiteral("SUPER + CTRL + Z"), QStringLiteral("Zoom in"), [] { wm::zoomBy(1); });
  hotkeys.bind(QStringLiteral("SUPER + CTRL + ALT + Z"), QStringLiteral("Reset zoom"), [] { wm::zoomReset(); });

  // utilities.lua binds these in a loop: SUPER + CTRL + 1..9 open the bar's panels in order.
  for (int panel = 1; panel <= 9; panel++) {
    hotkeys.bind(QStringLiteral("SUPER + CTRL + code:%1").arg(panel + 9), QStringLiteral("Bar panel %1").arg(panel), [panel] {
      qs::launchDetached({QStringLiteral("omarchy-shell"), QStringLiteral("-q"), QStringLiteral("shell"), QStringLiteral("togglePanelAt"), QStringLiteral("right"), QString::number(panel)});
    });
  }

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
