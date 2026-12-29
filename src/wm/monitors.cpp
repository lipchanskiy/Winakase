#include "monitors.h"

#include <QScreen>
#include <QtGui/qscreen_platform.h>

#include "wm.h"


#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QSet>

#include <algorithm>

namespace winakase::wm {

BlockPlan planBlocks(const QList<QString>& now, const QHash<QString, int>& before, QHash<QString, int>& remembered) {
  BlockPlan plan;
  QSet<int> taken;
  const auto give = [&](const QString& id, int block) {
    plan.blocks.insert(id, block);
    taken.insert(block);
  };
  for (const QString& id : now)
    if (before.contains(id)) give(id, before.value(id));
  for (const QString& id : now)
    if (!plan.blocks.contains(id) && remembered.contains(id) && !taken.contains(remembered.value(id))) give(id, remembered.value(id));
  QList<QPair<int, QString>> went;
  for (auto it = before.cbegin(); it != before.cend(); ++it)
    if (!now.contains(it.key())) went << qMakePair(it.value(), it.key());
  std::sort(went.begin(), went.end());
  for (const QString& id : now) {
    if (plan.blocks.contains(id)) continue;
    const auto free = std::find_if(went.cbegin(), went.cend(), [&](const auto& w) { return !taken.contains(w.first); });
    if (free != went.cend()) {
      plan.replaces.insert(id, free->second);
      give(id, free->first);
      continue;
    }
    int block = 0;
    while (taken.contains(block)) block++;
    give(id, block);
  }
  for (auto it = plan.blocks.cbegin(); it != plan.blocks.cend(); ++it) remembered.insert(it.key(), it.value());
  return plan;
}

namespace {

QRect fromRect(const RECT& r) { return QRect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1)); }

// The monitor itself, by the path of its device: maker, model and where it is plugged in.
QString identityOf(const QString& name) {
  if (GetSystemMetrics(SM_REMOTESESSION)) return QStringLiteral("remote ") + name;
  DISPLAY_DEVICEW device{};
  device.cb = sizeof(device);
  if (EnumDisplayDevicesW(reinterpret_cast<LPCWSTR>((QStringLiteral("\\\\.\\") + name).utf16()), 0, &device, EDD_GET_DEVICE_INTERFACE_NAME) && device.DeviceID[0])
    return QString::fromWCharArray(device.DeviceID);
  return name;
}

BOOL CALLBACK liveProc(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
  MONITORINFOEXW info{};
  info.cbSize = sizeof(info);
  if (!GetMonitorInfoW(monitor, &info)) return TRUE;
  LiveMonitor m;
  m.handle = monitor;
  m.name = screenName(QString::fromWCharArray(info.szDevice));
  m.full = fromRect(info.rcMonitor);
  m.work = fromRect(info.rcWork);
  reinterpret_cast<QList<LiveMonitor>*>(param)->append(m);
  return TRUE;
}

// For tests on a machine with one screen: a file of "name x y width height" lines, read again
// at `hyprctl reload`, whose parts of the screen are the monitors.
const QString& testMonitors() {
  static const QString file = qEnvironmentVariable("WINAKASE_TEST_MONITORS");
  return file;
}

} // namespace

QList<LiveMonitor> liveMonitors() {
  QList<LiveMonitor> found;
  if (!testMonitors().isEmpty()) {
    QFile file(testMonitors());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return found;
    for (const QString& line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
      const QStringList f = line.simplified().split(QLatin1Char(' '));
      if (f.size() != 5) continue;
      LiveMonitor m;
      m.id = m.name = f[0];
      m.full = m.work = QRect(f[1].toInt(), f[2].toInt(), f[3].toInt(), f[4].toInt());
      m.screen = QGuiApplication::primaryScreen();
      found << m;
    }
    return found;
  }
  EnumDisplayMonitors(nullptr, nullptr, liveProc, reinterpret_cast<LPARAM>(&found));
  return found;
}

void WindowManager::watchMonitors() {
  mMonitorTimer = new QTimer(this);
  mMonitorTimer->setSingleShot(true);
  mMonitorTimer->setInterval(500);
  connect(mMonitorTimer, &QTimer::timeout, this, &WindowManager::rebuildMonitors);
  // One change of monitors is several of Qt's: a remote session takes the screens away and
  // brings its own. What became of it is looked at once they are through.
  const auto changed = [this] {
    if (!mMonitorTimer->isActive()) mMonitorsChangedAt = QDateTime::currentMSecsSinceEpoch();
    mMonitorTimer->start();
  };
  connect(qGuiApp, &QGuiApplication::screenAdded, this, changed);
  connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this, changed](QScreen* gone) {
    for (auto& m : mMonitors)
      if (m.screen == gone) m.screen = nullptr;
    changed();
  });
  connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, changed);
}

void WindowManager::rebuildMonitors() {
  QList<LiveMonitor> live = liveMonitors();
  if (testMonitors().isEmpty()) {
    for (auto& m : live) {
      m.id = identityOf(m.name);
      for (QScreen* s : QGuiApplication::screens())
        if (const auto* native = s->nativeInterface<QNativeInterface::QWindowsScreen>(); native ? native->handle() == m.handle : screenName(s) == m.name) m.screen = s;
    }
    // Qt hears of a monitor a moment after Windows has it: asked again, and said. One it never
    // gets is a monitor all the same, which windows can be on.
    QStringList unknown;
    for (const auto& m : std::as_const(live))
      if (!m.screen) unknown << m.name;
    if (unknown.isEmpty()) {
      mMonitorTries = 0;
    } else if (QGuiApplication::platformName() != QLatin1String("windows") || mMonitorTries < 6) {
      live.removeIf([](const LiveMonitor& m) { return !m.screen; });
      if (mMonitorTimer && mMonitorTries++ < 6) mMonitorTimer->start();
    } else {
      qWarning("wm: Qt has no screen for %s", qPrintable(unknown.join(QStringLiteral(", "))));
    }
  }
  // None at all, for the moment a session or a dock changes: what there was stays known.
  if (live.isEmpty()) return;
  std::sort(live.begin(), live.end(), [](const LiveMonitor& a, const LiveMonitor& b) {
    return a.full.x() != b.full.x() ? a.full.x() < b.full.x() : a.full.y() < b.full.y();
  });

  QList<QString> now;
  for (const auto& m : std::as_const(live)) now << m.id;
  QHash<QString, int> before;
  QHash<int, Monitor> atBlock;
  for (const auto& m : std::as_const(mMonitors)) {
    before.insert(m.id, m.block);
    atBlock.insert(m.block, m);
    mLastShown.insert(m.id, (m.activeWorkspace - 1) % kSlots + 1);
  }
  const bool first = mMonitors.isEmpty();
  const Monitor focused = mMonitors.value(mFocusedMonitor);
  const BlockPlan plan = planBlocks(now, before, mBlocks);

  QList<Monitor> next;
  bool moved = false;
  for (const auto& l : std::as_const(live)) {
    Monitor m;
    m.id = l.id;
    m.name = l.name;
    m.screen = l.screen;
    m.block = plan.blocks.value(l.id);
    // What the block showed on the monitor that had it until now, else on this one last time.
    if (const auto was = atBlock.constFind(m.block); was != atBlock.cend() && (was->activeWorkspace - 1) / kSlots == m.block) {
      m.activeWorkspace = was->activeWorkspace;
      m.previousWorkspace = was->previousWorkspace;
    } else {
      m.activeWorkspace = m.block * kSlots + mLastShown.value(l.id, 1);
    }
    moved |= !before.contains(m.id);
    next << m;
    if (!l.screen) continue;
    // A display resized in place (an RDP window resized, a scale changed): the tiles
    // follow its new work area.
    connect(l.screen, &QScreen::availableGeometryChanged, this, &WindowManager::displayResized, Qt::UniqueConnection);
    connect(l.screen, &QScreen::geometryChanged, this, &WindowManager::displayResized, Qt::UniqueConnection);
  }
  moved |= next.size() != mMonitors.size();
  mMonitors = next;
  mPointerIn = {};
  QStringList names;
  for (const auto& m : std::as_const(next)) names << QStringLiteral("%1 (workspace %2)").arg(m.name).arg(m.activeWorkspace);
  qInfo("wm: monitors: %s", qPrintable(names.join(QStringLiteral(", "))));

  mFocusedMonitor = 0;
  int focus = 0;
  for (int i = 0; i < mMonitors.size(); i++)
    if (mMonitors[i].block == focused.block) mFocusedMonitor = i;
  mSpecialMonitor = qBound(0, mSpecialMonitor, int(mMonitors.size()) - 1);
  if (!first && moved) focus = moveWorkspaces(before, focused.activeWorkspace);
  if (!first) {
    for (auto& w : mWindows) {
      if (w.workspace > 0) setShown(w, w.workspace == activeOn(monitorOfWorkspace(w.workspace)));
    }
    placeFloating();
    writeJournal();
    relayoutShown();
    if (mSpecialShown) {
      relayout(mSpecialShown);
      showDim();
    }
    updateFloatingLayer();
    updateFullscreenBar();
    if (focus) focusWorkspace(focus);
    // Apps answer a change of scale on their own time.
    QTimer::singleShot(700, this, &WindowManager::relayoutShown);
  }
  refreshBorder();
  emit monitorsChanged();
  emit windowsChanged();
  emit workspacesChanged();
}

// All of a workspace's windows, its layout and its groups under another number.
void WindowManager::renumber(int from, int to) {
  if (from == to) return;
  for (auto& w : mWindows)
    if (w.workspace == from) w.workspace = to;
  if (auto tree = mTrees.find(from); tree != mTrees.end()) {
    mTrees[to] = std::move(tree->second);
    mTrees.erase(from);
  }
  if (const auto layout = mLayouts.constFind(from); layout != mLayouts.cend()) mLayouts.insert(to, *layout);
  else mLayouts.remove(to);
}

// Workspaces whose monitor went join another monitor's, after its own, and go back under
// their old numbers when it returns. Gives the workspace to focus, 0 for none.
int WindowManager::moveWorkspaces(const QHash<QString, int>& before, int focusedWorkspace) {
  const auto occupied = [this](int id) { return std::any_of(mWindows.cbegin(), mWindows.cend(), [id](const Window& w) { return w.workspace == id; }); };
  int focus = 0;
  // Back home first: that frees the numbers they had taken.
  for (const auto& m : std::as_const(mMonitors)) {
    if (before.contains(m.id)) continue;
    for (const int id : mGuests.keys()) {
      const Guest guest = mGuests.value(id);
      if (guest.monitor != m.id) continue;
      mGuests.remove(id);
      const int home = m.block * kSlots + guest.slot;
      if (!occupied(id) || occupied(home)) continue;
      qInfo("wm: workspace %d goes back to %d on %s", id, home, qPrintable(m.name));
      renumber(id, home);
      // The monitor it was on shows its own again.
      for (auto& other : mMonitors)
        if (other.activeWorkspace == id) {
          other.activeWorkspace = other.previousWorkspace > 0 && other.previousWorkspace != id ? other.previousWorkspace : other.block * kSlots + 1;
          if (&other == &mMonitors[mFocusedMonitor]) focus = home;
        }
    }
  }
  QList<int> homeless;
  for (const auto& w : std::as_const(mWindows)) {
    if (w.workspace < 1 || homeless.contains(w.workspace)) continue;
    const int block = (w.workspace - 1) / kSlots;
    if (std::none_of(mMonitors.cbegin(), mMonitors.cend(), [block](const Monitor& m) { return m.block == block; })) homeless << w.workspace;
  }
  std::sort(homeless.begin(), homeless.end());
  Monitor& host = mMonitors[mFocusedMonitor];
  for (const int id : std::as_const(homeless)) {
    // After the last one in use; with no room there, any that is free. Else it stays a guest
    // under its own number, which the bar lists after the monitor's.
    const int first = host.block * kSlots + 1;
    int last = 0, to = 0;
    for (int slot = 0; slot < kSlots; slot++)
      if (occupied(first + slot) || host.activeWorkspace == first + slot) last = slot + 1;
    if (last < kSlots) to = first + last;
    for (int slot = 0; !to && slot < kSlots; slot++)
      if (!occupied(first + slot) && host.activeWorkspace != first + slot) to = first + slot;
    if (!to) {
      if (id == focusedWorkspace) focus = id;
      continue;
    }
    Guest guest = mGuests.take(id);
    if (guest.monitor.isEmpty()) {
      guest.slot = (id - 1) % kSlots + 1;
      guest.monitor = before.key((id - 1) / kSlots, mBlocks.key((id - 1) / kSlots));
    }
    qInfo("wm: workspace %d joins %s as %d", id, qPrintable(host.name), to);
    renumber(id, to);
    mGuests.insert(to, guest);
    if (id == focusedWorkspace) focus = to;
  }
  return focus;
}

// ---------------------------------------------------------------- where floating windows are

// Kept while the user works, so that a change of monitors, in which Windows itself moves
// windows about, can be undone. What moves around one is not the user's doing.
void WindowManager::noteSpot(Window& w) {
  if (w.tiled || w.hiddenByUs || w.fullscreen || IsIconic(w.hwnd) || IsZoomed(w.hwnd)) return;
  const int i = monitorIndexOf(w.hwnd);
  QRect full;
  RECT r{};
  if (!monitorRects(i, &full, nullptr) || !GetWindowRect(w.hwnd, &r)) return;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (now - w.spotAt > 1500) w.spotBefore = w.spot;
  w.spot = {mMonitors[i].id, fromRect(r).translated(-full.topLeft())};
  w.spotAt = now;
}

void WindowManager::placeFloating() {
  for (auto& w : mWindows) {
    if (w.workspace < 1 || w.tiled || w.fullscreen || w.game || w.unmanageable || !IsWindow(w.hwnd) || IsIconic(w.hwnd)) continue;
    const int mon = monitorOfWorkspace(w.workspace);
    QRect full, work;
    if (!monitorRects(mon, &full, &work)) continue;
    const QString id = mMonitors[mon].id;
    const Spot& last = w.spotAt >= mMonitorsChangedAt - 1000 && !w.spotBefore.monitor.isEmpty() ? w.spotBefore : w.spot;
    if (last.monitor.isEmpty()) continue;
    if (last.monitor != id) w.away.insert(last.monitor, last.rect); // for when that one is back
    const bool back = last.monitor != id && w.away.contains(id);
    QRect to = (back ? w.away.take(id) : last.rect).translated(full.topLeft());
    // All of it in view, smaller if it must be.
    to.setSize(to.size().boundedTo(work.size()));
    to.moveLeft(qBound(work.left(), to.left(), work.right() - to.width() + 1));
    to.moveTop(qBound(work.top(), to.top(), work.bottom() - to.height() + 1));
    const bool zoomed = IsZoomed(w.hwnd);
    if (zoomed && monitorIndexOf(w.hwnd) == mon) continue;
    if (zoomed) {
      WINDOWPLACEMENT wp{};
      wp.length = sizeof(wp);
      GetWindowPlacement(w.hwnd, &wp);
      wp.rcNormalPosition = RECT{to.left(), to.top(), to.right() + 1, to.bottom() + 1};
      wp.showCmd = SW_SHOWMAXIMIZED;
      wp.flags = WPF_ASYNCWINDOWPLACEMENT;
      SetWindowPlacement(w.hwnd, &wp);
      continue;
    }
    RECT r{};
    GetWindowRect(w.hwnd, &r);
    if (fromRect(r) != to)
      SetWindowPos(w.hwnd, nullptr, to.x(), to.y(), to.width(), to.height(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    w.spot = w.spotBefore = {id, to.translated(-full.topLeft())};
  }
}

} // namespace winakase::wm
