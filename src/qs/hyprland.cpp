#include "hyprland.h"

#include "arrange.h"
#include "apps.h"
#include "keyboard.h"

#include "wm/hotkeys.h"
#include "wm/wm.h"

#include <QDeadlineTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScreen>
#include <QSet>
#include <QTimer>

#include <algorithm>

#include <windows.h>
#include <dwmapi.h>

namespace winakase::qs {
namespace {
Hyprland* gInstance = nullptr;
constexpr int kSlots = wm::WindowManager::kSlots;
}

void ObjectList::setValues(const QList<QObject*>& values) {
  if (values == mValues) return;
  mValues = values;
  emit valuesChanged();
}

QObject* HyprMonitor::activeWorkspace() const { return active; }

QVariantMap HyprMonitor::lastIpcObject() const {
  return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("description"), description},
          {QStringLiteral("x"), x}, {QStringLiteral("y"), y}, {QStringLiteral("width"), width},
          {QStringLiteral("height"), height}, {QStringLiteral("scale"), scale}, {QStringLiteral("focused"), focused},
          {QStringLiteral("activeWorkspace"), QVariantMap{{QStringLiteral("id"), active ? active->id : 0},
                                                          {QStringLiteral("name"), active ? active->name : QString()}}}};
}

HyprWorkspace::HyprWorkspace(int id, QObject* parent)
    : QObject(parent), id(id), name(QString::number(id)), mToplevels(new ObjectList(this)) {}

QVariantMap HyprWorkspace::lastIpcObject() const {
  return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name},
          {QStringLiteral("monitor"), mMonitor ? mMonitor->name : QString()},
          {QStringLiteral("windows"), int(mToplevels->values().size())}, {QStringLiteral("tiledLayout"), QStringLiteral("floating")}};
}

void HyprWorkspace::activate() {
  if (auto* wm = wm::WindowManager::instance()) wm->focusWorkspace(id);
}

QVariantMap HyprToplevel::lastIpcObject() const {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  // Its visible bounds as they are now, in logical pixels.
  RECT r{};
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(hwnd, &r);
  // By the monitor: an old app's own DPI is 96 whatever it is shown at.
  auto* on = mWorkspace && mWorkspace->mMonitor ? mWorkspace->mMonitor.data() : qobject_cast<HyprMonitor*>(gInstance->focusedMonitor());
  const qreal scale = on && on->scale > 0 ? on->scale : 1;
  const int left = on ? on->x : 0, top = on ? on->y : 0; // where the monitor starts isn't scaled
  return {{QStringLiteral("at"), QVariantList{left + qRound((r.left - left) / scale), top + qRound((r.top - top) / scale)}},
          {QStringLiteral("size"), QVariantList{qRound((r.right - r.left) / scale), qRound((r.bottom - r.top) / scale)}},
          {QStringLiteral("floating"), floating}, {QStringLiteral("pinned"), pinned}, {QStringLiteral("fullscreen"), fullscreen},
          {QStringLiteral("tags"), tags},
          {QStringLiteral("address"), address()}, {QStringLiteral("class"), appId.isEmpty() ? processName : appId},
          {QStringLiteral("initialClass"), className}, {QStringLiteral("title"), title}, {QStringLiteral("pid"), int(pid)},
          {QStringLiteral("workspace"), QVariantMap{{QStringLiteral("id"), mWorkspace ? mWorkspace->id : 0},
                                                    {QStringLiteral("name"), mWorkspace ? mWorkspace->name : QString()}}}};
}

namespace {
struct Terminal {
  QString appId, title;
  QSet<HWND> before; // the windows there were
  QDeadlineTimer until;
};
QList<Terminal> gTerminals;
} // namespace

void Hyprland::expectTerminal(const QString& appId, const QString& title) {
  const auto known = mToplevels.keys();
  gTerminals << Terminal{appId, title, QSet<HWND>(known.begin(), known.end()), QDeadlineTimer(15000)};
}

Hyprland::Hyprland(wm::WindowManager* wm, QObject* parent)
    : QObject(parent), mWm(wm), mWorkspaceList(new ObjectList(this)), mMonitorList(new ObjectList(this)),
      mToplevelList(new ObjectList(this)) {
  gInstance = this;
  // Coalesce bursts of WM changes into one model update.
  auto* pending = new QTimer(this);
  pending->setSingleShot(true);
  pending->setInterval(0);
  connect(pending, &QTimer::timeout, this, &Hyprland::sync);
  for (auto signal : {&wm::WindowManager::workspacesChanged, &wm::WindowManager::monitorsChanged,
                      &wm::WindowManager::windowsChanged, &wm::WindowManager::activeWindowChanged}) {
    connect(wm, signal, pending, qOverload<>(&QTimer::start));
  }
  connect(wm, &wm::WindowManager::rawEvent, this, [this](const QString& name, const QString& data) {
    emit rawEvent(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("data"), data}});
  });
  // Windows tells only the window typed in that its layout changed, so this one looks.
  auto* layout = new QTimer(this);
  layout->setInterval(300);
  connect(layout, &QTimer::timeout, this, [this] {
    if (const QString now = keyboard::changed(); !now.isEmpty())
      emit rawEvent(QVariantMap{{QStringLiteral("name"), QStringLiteral("activelayout")}, {QStringLiteral("data"), now}});
  });
  layout->start();
  sync();
}

Hyprland* Hyprland::instance() { return gInstance; }

HyprWorkspace* Hyprland::workspaceFor(int id) {
  auto*& ws = mWorkspaces[id];
  if (!ws) {
    ws = new HyprWorkspace(id, this);
    if (id < 0) ws->name = QStringLiteral("special:") + mWm->specialName(id);
  }
  return ws;
}

void Hyprland::sync() {
  const auto& monitors = mWm->monitors();
  const auto windows = mWm->windows();

  // Workspaces that exist: shown on a monitor, or holding windows.
  QSet<int> ids;
  for (const auto& m : monitors) ids.insert(m.activeWorkspace);
  for (const auto& w : windows) {
    if (!w.unmanageable && w.workspace > 0) ids.insert(w.workspace);
  }

  // Monitors.
  QList<QObject*> monitorValues;
  QSet<QString> liveMonitors;
  for (int i = 0; i < monitors.size(); i++) {
    const auto& src = monitors[i];
    auto*& m = mMonitors[src.name];
    if (!m) m = new HyprMonitor(this);
    liveMonitors.insert(src.name);
    m->id = i;
    m->name = src.name;
    if (src.screen) {
      const QRect g = src.screen->geometry();
      const qreal dpr = src.screen->devicePixelRatio();
      m->description = src.screen->manufacturer() + QLatin1Char(' ') + src.screen->model();
      m->x = g.x();
      m->y = g.y();
      m->width = qRound(g.width() * dpr);
      m->height = qRound(g.height() * dpr);
      m->scale = dpr;
    }
    m->focused = i == mWm->focusedMonitor();
    HyprWorkspace* active = workspaceFor(src.activeWorkspace);
    const bool activeChanged = m->active != active;
    m->active = active;
    emit m->changed();
    if (activeChanged) emit m->activeWorkspaceChanged();
    monitorValues << m;
  }
  for (auto it = mMonitors.begin(); it != mMonitors.end();) {
    if (!liveMonitors.contains(it.key())) {
      it.value()->deleteLater();
      it = mMonitors.erase(it);
    } else {
      ++it;
    }
  }

  // Toplevels.
  QList<QObject*> toplevelValues;
  QSet<HWND> liveWindows;
  QHash<int, QList<QObject*>> perWorkspace;
  for (const auto& w : windows) {
    auto*& t = mToplevels[w.hwnd];
    if (!t) {
      t = new HyprToplevel(this);
      t->mWayland = new WaylandToplevel(t);
      t->mWayland->hwnd = w.hwnd;
      t->mWayland->appId = DesktopEntries::appIdOf(w.hwnd);
    }
    liveWindows.insert(w.hwnd);
    t->hwnd = w.hwnd;
    t->title = w.title;
    // The new window of a script's terminal: known by its title, for a short while.
    if (t->appId.isEmpty()) {
      gTerminals.removeIf([](const Terminal& p) { return p.until.hasExpired(); });
      for (qsizetype i = 0; i < gTerminals.size(); i++) {
        if (gTerminals[i].before.contains(w.hwnd) || gTerminals[i].title != w.title) continue;
        t->appId = gTerminals.takeAt(i).appId;
        break;
      }
    }
    t->className = w.className;
    t->processName = w.processName;
    t->activated = w.hwnd == mWm->activeWindow();
    t->floating = !w.tiled;
    t->pinned = w.pinned;
    t->fullscreen = w.fullscreen == 1 ? 2 : w.fullscreen == 2 ? 1 : 0; // Hyprland's numbers
    t->tags = w.tags;
    t->mWayland->title = w.title;
    t->mWayland->activated = t->activated;
    emit t->mWayland->changed();
    t->mWorkspace = w.unmanageable ? nullptr : workspaceFor(w.workspace);
    emit t->changed();
    toplevelValues << t;
    if (!w.unmanageable) perWorkspace[w.workspace] << t;
  }
  for (auto it = mToplevels.begin(); it != mToplevels.end();) {
    if (!liveWindows.contains(it.key())) {
      it.value()->deleteLater();
      it = mToplevels.erase(it);
    } else {
      ++it;
    }
  }

  // Workspaces.
  QList<int> sorted(ids.begin(), ids.end());
  std::sort(sorted.begin(), sorted.end());
  QList<QObject*> workspaceValues;
  const int focusedId = monitors.isEmpty() ? 0 : monitors[mWm->focusedMonitor()].activeWorkspace;
  for (int id : sorted) {
    HyprWorkspace* ws = workspaceFor(id);
    const int mon = mWm->monitorOfWorkspace(id);
    ws->mMonitor = mon >= 0 && mon < monitors.size() ? mMonitors.value(monitors[mon].name) : nullptr;
    ws->active = mon >= 0 && mon < monitors.size() && monitors[mon].activeWorkspace == id;
    ws->focused = id == focusedId;
    ws->toplevels()->setValues(perWorkspace.value(id));
    emit ws->changed();
    workspaceValues << ws;
  }
  for (auto it = mWorkspaces.begin(); it != mWorkspaces.end();) {
    // Special ones stay out of the list (the bar's), but their windows know them by name.
    if (!ids.contains(it.key()) && !perWorkspace.contains(it.key())) {
      it.value()->deleteLater();
      it = mWorkspaces.erase(it);
    } else {
      ++it;
    }
  }

  mMonitorList->setValues(monitorValues);
  mToplevelList->setValues(toplevelValues);
  mWorkspaceList->setValues(workspaceValues);

  HyprMonitor* focused = monitors.isEmpty() ? nullptr : mMonitors.value(monitors[mWm->focusedMonitor()].name);
  if (focused != mFocusedMonitor) {
    mFocusedMonitor = focused;
    emit focusedMonitorChanged();
  }
  emit focusedWorkspaceChanged();
  HyprToplevel* active = mToplevels.value(mWm->activeWindow());
  if (active != mActiveToplevel) {
    mActiveToplevel = active;
    emit activeToplevelChanged();
  }
}

QObject* Hyprland::monitorFor(QObject* screen) const {
  const QString name = screen ? screen->property("name").toString() : QString();
  if (auto* m = mMonitors.value(name)) return m;
  return mFocusedMonitor;
}

bool Hyprland::dispatch(const QString& request) {
  const auto action = parseDispatch(request);
  if (!action) {
    qInfo("hyprland: unsupported dispatch '%s'", qPrintable(request.trimmed().left(160)));
    return false;
  }
  action();
  return true;
}

std::function<void()> Hyprland::parseDispatch(const QString& request) const {
  const QString r = request.trimmed();
  wm::WindowManager* wm = mWm;
  QRegularExpressionMatch m;
  auto matches = [&](const char* pattern) {
    m = QRegularExpression(QString::fromLatin1(pattern)).match(r);
    return m.hasMatch();
  };
  auto monitorArg = [&](int group) {
    const QString name = m.captured(group);
    return name.isEmpty() ? -1 : wm->monitorIndexByName(name);
  };
  auto focusSpec = [wm](const QString& spec) -> std::function<void()> {
    if (spec == QLatin1String("m+1") || spec == QLatin1String("e+1") || spec == QLatin1String("r+1")) return [wm] { wm->focusRelative(1); };
    if (spec == QLatin1String("m-1") || spec == QLatin1String("e-1") || spec == QLatin1String("r-1")) return [wm] { wm->focusRelative(-1); };
    if (spec == QLatin1String("previous") || spec == QLatin1String("previous_per_monitor")) return [wm] { wm->focusPreviousOnMonitor(); };
    if (const int id = spec.toInt(); id > 0) return [wm, id] { wm->focusWorkspace(id); };
    return {};
  };
  auto direction = [](const QString& d) -> QChar {
    const QString l = d.toLower();
    if (l == QLatin1String("l") || l == QLatin1String("left")) return QLatin1Char('l');
    if (l == QLatin1String("r") || l == QLatin1String("right")) return QLatin1Char('r');
    if (l == QLatin1String("u") || l == QLatin1String("up") || l == QLatin1String("t")) return QLatin1Char('u');
    if (l == QLatin1String("d") || l == QLatin1String("down") || l == QLatin1String("b")) return QLatin1Char('d');
    return {};
  };

  // hl.dsp.window.<what>({ window = "address:0x...", ... }): the same command, on that window.
  if (matches(R"re(^(hl\.dsp\.window\.\w+\(\s*\{.*?),?\s*\bwindow\s*=\s*"address:0x([0-9a-fA-F]+)"\s*,?\s*(.*)$)re")) {
    const auto hwnd = reinterpret_cast<HWND>(m.captured(2).toULongLong(nullptr, 16));
    const QString head = m.captured(1), tail = m.captured(3);
    const bool middle = !head.trimmed().endsWith(QLatin1Char('{')) && !tail.startsWith(QLatin1Char('}'));
    QString rest = head.trimmed() + (middle ? QStringLiteral(", ") : QStringLiteral(" ")) + tail;
    static const QRegularExpression empty(QStringLiteral(R"(\(\s*\{\s*\}\s*\)$)"));
    rest.replace(empty, QStringLiteral("()"));
    auto action = parseDispatch(rest);
    if (!action) return {};
    return [wm, hwnd, action] { wm->withTarget(hwnd, action); };
  }
  if (matches(R"re(^hl\.dsp\.window\.pin\(\s*\)$)re")) return [wm] { wm->togglePin(); };
  if (matches(R"re(^hl\.dsp\.window\.center\(\s*\)$)re")) return [wm] { wm->centerWindow(); };
  if (matches(R"re(^hl\.dsp\.window\.tag\(\s*\{\s*tag\s*=\s*"([^"]+)"\s*\}\s*\)$)re")) {
    const QString tag = m.captured(1);
    return [wm, tag] { wm->tagWindow(tag); };
  }
  if (matches(R"re(^hl\.dsp\.window\.(move|resize)\(\s*\{\s*x\s*=\s*(-?\d+)\s*,\s*y\s*=\s*(-?\d+)\s*\}\s*\)$)re")) {
    const bool move = m.captured(1) == QLatin1String("move");
    const int x = m.captured(2).toInt(), y = m.captured(3).toInt();
    return [wm, move, x, y] { move ? wm->moveWindowTo(x, y) : wm->resizeWindowTo(x, y); };
  }
  if (request.trimmed() == QLatin1String("o.universal_paste")) return [] { if (auto* keys = wm::Hotkeys::instance()) keys->paste(); };
  // The dock turns a window's animation off around a restore; Windows has none here.
  if (matches(R"re(^hl\.dsp\.window\.set_prop\(.*"no_anim".*\)$)re")) return [] {};

  // Omarchy's Lua helpers (default/hypr/monitor-workspaces.lua).
  if (matches(R"re(^o\.workspaces\.focus\(\s*(\d+)\s*(?:,\s*"([^"]*)")?\s*\)$)re")) {
    const int slot = m.captured(1).toInt(), mon = monitorArg(2);
    return [wm, slot, mon] { wm->focusSlot(slot, mon); };
  }
  if (matches(R"re(^o\.workspaces\.move_window\(\s*(\d+)\s*(?:,\s*(true|false))?\s*\)$)re")) {
    const int slot = m.captured(1).toInt();
    const bool follow = m.captured(2) != QLatin1String("false");
    return [wm, slot, follow] { wm->moveActiveToSlot(slot, follow); };
  }
  if (matches(R"re(^o\.workspaces\.move_to_monitor\(\s*"(\w+)"\s*\)$)re")) {
    const QChar d = direction(m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->moveWorkspaceToMonitor(d); };
  }
  if (matches(R"re(^o\.workspaces\.move_window_to_monitor\(\s*"(\w+)"\s*\)$)re")) {
    const QChar d = direction(m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->moveActiveToMonitor(d); };
  }
  // Hyprland Lua dispatchers.
  if (matches(R"re(^hl\.dsp\.focus\(\s*\{\s*monitor\s*=\s*"([+-]\d+)"\s*\}\s*\)$)re")) {
    const int delta = m.captured(1).toInt();
    return [wm, delta] { wm->focusMonitorRelative(delta); };
  }
  if (matches(R"re(^hl\.dsp\.window\.cycle_next\(\s*(?:\{\s*next\s*=\s*(true|false)\s*\})?\s*\)$)re")) {
    const bool next = m.captured(1) != QLatin1String("false");
    return [wm, next] { wm->cycleWindows(next); };
  }
  // Raising is what cycling already does; lowering the window left behind is moot here.
  if (matches(R"re(^hl\.dsp\.window\.(bring_to_top\(\s*\)|alter_zorder\(.*\))$)re")) return [] {};
  if (matches(R"re(^hl\.dsp\.workspace\.toggle_special\(\s*"([^"]+)"\s*\)$)re")) {
    const QString name = m.captured(1);
    return [wm, name] { wm->toggleSpecial(name); };
  }
  if (matches(R"re(^hl\.dsp\.window\.move\(\s*\{\s*workspace\s*=\s*"special:([^"]+)"\s*(?:,\s*follow\s*=\s*(true|false))?\s*\}\s*\)$)re")) {
    const QString name = m.captured(1);
    const bool follow = m.captured(2) == QLatin1String("true");
    return [wm, name, follow] { wm->moveActiveToSpecial(name, follow); };
  }
  if (matches(R"re(^hl\.dsp\.focus\(\s*\{\s*workspace\s*=\s*"([^"]+)"\s*\}\s*\)$)re")) return focusSpec(m.captured(1));
  // focuswindow address:0x...: the dock's click on a running app. Its workspace comes up.
  if (matches(R"re(^hl\.dsp\.focus\(\s*\{\s*window\s*=\s*"address:0x([0-9a-fA-F]+)"\s*\}\s*\)$)re")) {
    const auto hwnd = reinterpret_cast<HWND>(m.captured(1).toULongLong(nullptr, 16));
    return [wm, hwnd] {
      if (IsWindow(hwnd)) wm->focusWindow(hwnd);
    };
  }
  if (matches(R"re(^hl\.dsp\.window\.move\(\s*\{\s*workspace\s*=\s*"(\d+)"\s*(?:,\s*follow\s*=\s*(true|false))?\s*\}\s*\)$)re")) {
    const int id = m.captured(1).toInt();
    const bool follow = m.captured(2) != QLatin1String("false");
    return [wm, id, follow] { wm->moveActiveToWorkspace(id, follow); };
  }
  if (matches(R"re(^hl\.dsp\.window\.close\(\s*\)$)re")) return [wm] { wm->closeActive(); };
  if (matches(R"re(^hl\.dsp\.layout\(\s*"togglesplit"\s*\)$)re")) return [wm] { wm->toggleSplit(); };
  if (matches(R"re(^hl\.dsp\.window\.float\(\s*\{\s*action\s*=\s*"toggle"\s*\}\s*\)$)re")) return [wm] { wm->toggleFloating(); };
  if (matches(R"re(^hl\.dsp\.window\.fullscreen\(\s*\{\s*mode\s*=\s*"(fullscreen|maximized)"\s*\}\s*\)$)re")) {
    const int mode = m.captured(1) == QLatin1String("fullscreen") ? 1 : 2;
    return [wm, mode] { wm->toggleFullscreen(mode); };
  }
  if (matches(R"re(^hl\.dsp\.focus\(\s*\{\s*direction\s*=\s*"(\w+)"\s*\}\s*\)$)re")) {
    const QChar d = direction(m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->focusDirection(d); };
  }
  if (matches(R"re(^hl\.dsp\.window\.swap\(\s*\{\s*direction\s*=\s*"(\w+)"\s*\}\s*\)$)re")) {
    const QChar d = direction(m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->swapDirection(d); };
  }
  if (matches(R"re(^hl\.dsp\.window\.resize\(\s*\{\s*x\s*=\s*(-?\d+)\s*,\s*y\s*=\s*(-?\d+)\s*,\s*relative\s*=\s*true\s*\}\s*\)$)re")) {
    const int dx = m.captured(1).toInt(), dy = m.captured(2).toInt();
    return [wm, dx, dy] { wm->resizeActive(dx, dy); };
  }
  // Classic dispatchers.
  if (matches(R"re(^workspace\s+(\S+)$)re")) return focusSpec(m.captured(1));
  if (matches(R"re(^movetoworkspace(silent)?\s+(\d+)$)re")) {
    const int id = m.captured(2).toInt();
    const bool follow = m.captured(1).isEmpty();
    return [wm, id, follow] { wm->moveActiveToWorkspace(id, follow); };
  }
  if (matches(R"re(^killactive$)re")) return [wm] { wm->closeActive(); };
  if (matches(R"re(^togglespecialworkspace(?:\s+(\S+))?$)re")) {
    const QString name = m.captured(1).isEmpty() ? QStringLiteral("special") : m.captured(1);
    return [wm, name] { wm->toggleSpecial(name); };
  }
  if (matches(R"re(^movetoworkspace(silent)?\s+special:(\S+)$)re")) {
    const QString name = m.captured(2);
    const bool follow = m.captured(1).isEmpty();
    return [wm, name, follow] { wm->moveActiveToSpecial(name, follow); };
  }
  if (matches(R"re(^focusmonitor\s+([+-]\d+)$)re")) {
    const int delta = m.captured(1).toInt();
    return [wm, delta] { wm->focusMonitorRelative(delta); };
  }
  if (matches(R"re(^cyclenext(?:\s+(prev))?$)re")) {
    const bool next = m.captured(1).isEmpty();
    return [wm, next] { wm->cycleWindows(next); };
  }
  if (matches(R"re(^togglefloating$)re")) return [wm] { wm->toggleFloating(); };
  if (matches(R"re(^fullscreen(?:\s+([01]))?$)re")) {
    const int mode = m.captured(1) == QLatin1String("1") ? 2 : 1;
    return [wm, mode] { wm->toggleFullscreen(mode); };
  }
  if (matches(R"re(^layoutmsg\s+togglesplit$)re")) return [wm] { wm->toggleSplit(); };
  // Groups (Omarchy's tiling.lua and Hyprland's classic names).
  if (matches(R"re(^(?:hl\.dsp\.group\.toggle\(\s*\)|togglegroup)$)re")) return [wm] { wm->toggleGroup(); };
  if (matches(R"re(^(?:hl\.dsp\.window\.move\(\s*\{\s*out_of_group\s*=\s*true\s*\}\s*\)|moveoutofgroup)$)re"))
    return [wm] { wm->moveOutOfGroup(); };
  if (matches(R"re(^(?:hl\.dsp\.window\.move\(\s*\{\s*into_group\s*=\s*"(\w+)"\s*\}\s*\)|moveintogroup\s+(\w+))$)re")) {
    const QChar d = direction(m.captured(1).isEmpty() ? m.captured(2) : m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->moveIntoGroup(d); };
  }
  if (matches(R"re(^hl\.dsp\.group\.(next|prev)\(\s*\)$)re")) {
    const int delta = m.captured(1) == QLatin1String("next") ? 1 : -1;
    return [wm, delta] { wm->groupCycle(delta); };
  }
  if (matches(R"re(^hl\.dsp\.group\.active\(\s*\{\s*index\s*=\s*(\d+)\s*\}\s*\)$)re")) {
    const int index = m.captured(1).toInt();
    return [wm, index] { wm->groupActivate(index); };
  }
  if (matches(R"re(^changegroupactive\s+(f|b|\d+)$)re")) {
    const QString arg = m.captured(1);
    if (arg == QLatin1String("f")) return [wm] { wm->groupCycle(1); };
    if (arg == QLatin1String("b")) return [wm] { wm->groupCycle(-1); };
    const int index = arg.toInt();
    return [wm, index] { wm->groupActivate(index); };
  }
  // Hyprland's focuswindow: class:<regex> (here the program, e.g. chrome.exe, or the
  // window class) or title:<regex>.
  if (matches(R"re(^focuswindow\s+(class|title):(.+)$)re")) {
    const bool byTitle = m.captured(1) == QLatin1String("title");
    const QRegularExpression re(m.captured(2), QRegularExpression::CaseInsensitiveOption);
    if (!re.isValid()) return {};
    return [wm, byTitle, re] {
      for (const auto& w : wm->windows()) {
        wchar_t text[512];
        const QString title = QString::fromWCharArray(text, GetWindowTextW(w.hwnd, text, 512));
        const bool hit = byTitle ? re.match(title).hasMatch()
                                 : re.match(w.processName).hasMatch() || re.match(w.className).hasMatch();
        if (hit) {
          wm->focusWindow(w.hwnd);
          return;
        }
      }
    };
  }
  if (matches(R"re(^movefocus\s+(\w+)$)re")) {
    const QChar d = direction(m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->focusDirection(d); };
  }
  if (matches(R"re(^swapwindow\s+(\w+)$)re")) {
    const QChar d = direction(m.captured(1));
    if (d.isNull()) return {};
    return [wm, d] { wm->swapDirection(d); };
  }
  if (matches(R"re(^resizeactive\s+(-?\d+)\s+(-?\d+)$)re")) {
    const int dx = m.captured(1).toInt(), dy = m.captured(2).toInt();
    return [wm, dx, dy] { wm->resizeActive(dx, dy); };
  }
  return {};
}

QByteArray Hyprland::json(const QString& what) const {
  auto toJson = [](const QVariantMap& map) { return QJsonObject::fromVariantMap(map); };
  QJsonArray array;
  if (what == QLatin1String("monitors")) {
    for (auto* o : mMonitorList->values()) {
      QJsonObject m = toJson(static_cast<HyprMonitor*>(o)->lastIpcObject());
      const QJsonObject about = arrange::describe(m.value(QStringLiteral("name")).toString());
      for (auto it = about.begin(); it != about.end(); ++it) m.insert(it.key(), it.value());
      array << m;
    }
  } else if (what == QLatin1String("workspaces")) {
    for (auto* o : mWorkspaceList->values()) array << toJson(static_cast<HyprWorkspace*>(o)->lastIpcObject());
  } else if (what == QLatin1String("clients")) {
    for (auto* o : mToplevelList->values()) array << toJson(static_cast<HyprToplevel*>(o)->lastIpcObject());
  } else if (what == QLatin1String("activeworkspace")) {
    auto* ws = qobject_cast<HyprWorkspace*>(focusedWorkspace());
    return QJsonDocument(toJson(ws ? ws->lastIpcObject() : QVariantMap{})).toJson(QJsonDocument::Compact);
  } else if (what == QLatin1String("activewindow")) {
    return QJsonDocument(toJson(mActiveToplevel ? mActiveToplevel->lastIpcObject() : QVariantMap{})).toJson(QJsonDocument::Compact);
  } else if (what == QLatin1String("devices")) {
    return R"({"mice":[],"keyboards":)" + keyboard::devicesJson() + R"(,"tablets":[],"touch":[],"switches":[]})";
  } else {
    return {};
  }
  return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

} // namespace winakase::qs

namespace winakase::qs {

void WaylandToplevel::activate() {
  if (auto* wm = wm::WindowManager::instance()) wm->activate(hwnd);
}

// The dock's "close": the app is asked, as by its own close button.
void WaylandToplevel::close() {
  if (IsWindow(hwnd)) PostMessageW(hwnd, WM_CLOSE, 0, 0);
}

} // namespace winakase::qs
