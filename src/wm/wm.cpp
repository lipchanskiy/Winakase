#include "wm.h"

#include "cloak.h"
#include "qs/appbar.h"
#include "qs/tray.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QRegularExpression>
#include <QGuiApplication>
#include <QScreen>
#include <QtGui/qscreen_platform.h>
#include <QSet>
#include <QTextStream>
#include <QTimer>
#include <QDateTime>

#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <utility>

namespace winakase::wm {
QString screenName(const QString& deviceName) {
  QString n = deviceName;
  if (n.startsWith(QLatin1String("\\\\.\\"))) n = n.mid(4);
  return n;
}

QString screenName(const QScreen* screen) {
  if (!screen) return {};
  if (const auto* native = screen->nativeInterface<QNativeInterface::QWindowsScreen>()) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(native->handle(), &info)) return screenName(QString::fromWCharArray(info.szDevice));
  }
  return screenName(screen->name()); // gone already, or no screen of Windows' (the tests)
}

namespace {

WindowManager* gInstance = nullptr;

QString windowText(HWND hwnd) {
  wchar_t buf[512];
  const int n = GetWindowTextW(hwnd, buf, 512);
  return QString::fromWCharArray(buf, n);
}

QString windowClass(HWND hwnd) {
  wchar_t buf[256];
  const int n = GetClassNameW(hwnd, buf, 256);
  return QString::fromWCharArray(buf, n);
}

QString processNameOf(HWND hwnd) {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  wchar_t buf[MAX_PATH];
  DWORD size = MAX_PATH;
  QString name;
  if (QueryFullProcessImageNameW(process, 0, buf, &size)) name = QFileInfo(QString::fromWCharArray(buf, int(size))).fileName();
  CloseHandle(process);
  return name;
}

// Windows 11 frame attributes (older SDKs lack the names).
constexpr DWORD kDwmBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr DWORD kDwmCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr COLORREF kDwmColorDefault = 0xFFFFFFFF;
constexpr int kCornerDefault = 0, kCornerSquare = 1, kCornerRound = 2;

// Puts a window's frame back the way the app had it: no border colour of ours, rounded.
void resetFrame(HWND hwnd) {
  const COLORREF color = kDwmColorDefault;
  DwmSetWindowAttribute(hwnd, kDwmBorderColor, &color, sizeof(color));
  const int corner = kCornerDefault;
  DwmSetWindowAttribute(hwnd, kDwmCornerPreference, &corner, sizeof(corner));
}

// Layered for as long as it is see-through (`alpha` under 255). `ours`: made so by us
// before. False where a window doesn't take it, or is layered already: how much of it
// shows is its app's business then.
bool setSeeThrough(HWND hwnd, int alpha, bool ours) {
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
  if (alpha >= 255) {
    if (!ours) return true;
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
    return true;
  }
  if (ours) return SetLayeredWindowAttributes(hwnd, 0, BYTE(alpha), LWA_ALPHA);
  if (style & WS_EX_LAYERED) return false;
  SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED);
  if (SetLayeredWindowAttributes(hwnd, 0, BYTE(alpha), LWA_ALPHA)) return true;
  SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style);
  return false;
}

QString stateFolder() {
  QString home = qEnvironmentVariable("HOME");
  if (home.size() > 2 && home[0] == QLatin1Char('/') && home[2] == QLatin1Char(':')) home.remove(0, 1); // "/C:/..." (posix style)
  return home + QStringLiteral("/.local/state/omarchy/");
}

void saveLayout(const QString& name, const QString& line) {
  const QString dir = stateFolder() + QStringLiteral("workspace-layouts/");
  QDir().mkpath(dir);
  if (QFile f(dir + name + QStringLiteral(".lua")); f.open(QIODevice::WriteOnly)) f.write((line + QLatin1Char('\n')).toUtf8());
}

bool isCloaked(HWND hwnd) {
  DWORD cloaked = 0;
  return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}

void CALLBACK winEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
  if (!gInstance || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
  // A window that closed quickly is gone by the time its end is told, and has no ancestors to
  // ask for: dropped here, it would keep its tile for good.
  if (IsWindow(hwnd) ? GetAncestor(hwnd, GA_ROOT) != hwnd : event != EVENT_OBJECT_DESTROY && event != EVENT_OBJECT_HIDE) return;
  // Arrived inside a call to Explorer (see cloaking()): it waits its turn, and so do those
  // after it, to keep their order.
  static QList<std::pair<DWORD, HWND>> waiting;
  if (!cloaking() && waiting.isEmpty()) {
    gInstance->onWinEvent(event, hwnd);
    return;
  }
  waiting.append({event, hwnd});
  if (waiting.size() > 1) return;
  static const auto drain = [](auto&& self) -> void {
    QTimer::singleShot(0, gInstance, [self] {
      if (cloaking()) return self(self);
      const auto events = std::exchange(waiting, {});
      for (const auto& [e, w] : events) gInstance->onWinEvent(e, w);
    });
  };
  drain(drain);
}

BOOL CALLBACK enumProc(HWND hwnd, LPARAM param) {
  reinterpret_cast<QList<HWND>*>(param)->append(hwnd);
  return TRUE;
}

} // namespace

WindowManager::WindowManager(const QString& journalPath, QObject* parent): QObject(parent), mJournalPath(journalPath) {
  gInstance = this;
  Tiler::minSizeOf = [this](HWND hwnd) { return mMinSize.value(hwnd); };
  // The floating layer follows whatever changed: workspaces shown, windows tiled or
  // floated, hidden, minimized. Once per turn of the event loop.
  mLayerTimer = new QTimer(this);
  mLayerTimer->setSingleShot(true);
  mLayerTimer->setInterval(0);
  connect(mLayerTimer, &QTimer::timeout, this, &WindowManager::updateFloatingLayer);
  for (auto changed : {&WindowManager::windowsChanged, &WindowManager::workspacesChanged, &WindowManager::activeWindowChanged})
    connect(this, changed, mLayerTimer, qOverload<>(&QTimer::start));
  mSettleTimer = new QTimer(this);
  mSettleTimer->setSingleShot(true);
  mSettleTimer->setInterval(250);
  connect(mSettleTimer, &QTimer::timeout, this, &WindowManager::settle);
}

WindowManager::~WindowManager() {
  if (mDim) DestroyWindow(mDim);
  for (auto hook : mHooks) {
    if (hook) UnhookWinEvent(hook);
  }
  restoreAll();
  gInstance = nullptr;
}

WindowManager* WindowManager::instance() { return gInstance; }

QRect visibleRect(HWND hwnd) {
  RECT r{};
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(hwnd, &r);
  return QRect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1));
}

// A place on a monitor that is gone by now: the same size on the nearest one there is.
static void intoView(RECT& r) {
  if (MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) return;
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) return;
  const LONG w = std::min(r.right - r.left, mi.rcWork.right - mi.rcWork.left), h = std::min(r.bottom - r.top, mi.rcWork.bottom - mi.rcWork.top);
  const LONG x = std::clamp(r.left, mi.rcWork.left, mi.rcWork.right - w), y = std::clamp(r.top, mi.rcWork.top, mi.rcWork.bottom - h);
  r = {x, y, x + w, y + h};
}

int WindowManager::restoreFromJournal(const QString& journalPath) {
  QFile file(journalPath);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return 0;
  int restored = 0;
  QTextStream in(&file);
  // "<hwnd> <pid>": hidden by us. "<hwnd> <pid> P <showCmd> <l> <t> <r> <b>": where the
  // window was before the layout moved it (written before the "hidden" lines).
  while (!in.atEnd()) {
    const QStringList parts = in.readLine().split(QLatin1Char(' '));
    if (parts.size() == 2 && parts[0] == QLatin1String("T")) {
      // "T <state>": the taskbar's auto-hide state before the shell, and it was hidden.
      APPBARDATA abd{};
      abd.cbSize = sizeof(abd);
      abd.hWnd = qs::explorerTray();
      abd.lParam = LPARAM(parts[1].toUInt());
      SHAppBarMessage(ABM_SETSTATE, &abd);
      for (HWND w = FindWindowExW(nullptr, nullptr, L"Shell_SecondaryTrayWnd", nullptr); w; w = FindWindowExW(nullptr, w, L"Shell_SecondaryTrayWnd", nullptr))
        ShowWindow(w, SW_SHOWNA);
      if (abd.hWnd) ShowWindow(abd.hWnd, SW_SHOWNA);
      continue;
    }
    if (parts.size() < 2) continue;
    const auto hwnd = reinterpret_cast<HWND>(parts[0].toULongLong(nullptr, 16));
    DWORD pid = 0;
    // HWNDs get reused; only touch the window if it still belongs to the same process.
    if (!IsWindow(hwnd) || !GetWindowThreadProcessId(hwnd, &pid) || pid != parts[1].toULong()) continue;
    resetFrame(hwnd);
    if (parts.size() == 8 && parts[2] == QLatin1String("P")) {
      // Screen coordinates in physical pixels (this process is per-monitor DPI aware).
      if (parts[3] == QLatin1String("2") || parts[3] == QLatin1String("3")) {
        // Minimized before the shell: minimized again, with its restored rectangle.
        if (!IsWindowVisible(hwnd)) restored++;
        RECT r{parts[4].toInt(), parts[5].toInt(), parts[6].toInt(), parts[7].toInt()};
        intoView(r);
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        GetWindowPlacement(hwnd, &wp);
        // Placement rectangles are relative to the work area, not the screen.
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
          OffsetRect(&r, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
        wp.rcNormalPosition = r;
        wp.flags = parts[3] == QLatin1String("3") ? WPF_RESTORETOMAXIMIZED : 0;
        wp.showCmd = SW_SHOWMINNOACTIVE;
        SetWindowPlacement(hwnd, &wp);
      } else if (parts[3] == QLatin1String("1")) {
        if (!IsWindowVisible(hwnd)) restored++;
        ShowWindowAsync(hwnd, SW_SHOWMAXIMIZED);
      } else {
        if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        RECT r{parts[4].toInt(), parts[5].toInt(), parts[6].toInt(), parts[7].toInt()};
        intoView(r);
        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
      }
      continue;
    }
    if (parts.size() >= 3 && parts[2] == QLatin1String("F")) {
      // Put in the topmost band by us, floating over the tiles: out of it again.
      SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
      continue;
    }
    if (parts.size() >= 3 && parts[2] == QLatin1String("O")) {
      setSeeThrough(hwnd, 255, true);
      continue;
    }
    if (parts.size() >= 3 && parts[2] == QLatin1String("C")) {
      // Cloaked by us: uncloak (it never stopped being "visible").
      if (setCloaked(hwnd, false)) restored++;
      else qWarning("wm: could not uncloak a window of process %lu", pid);
      continue;
    }
    if (!IsWindowVisible(hwnd)) {
      ShowWindowAsync(hwnd, SW_SHOWNA);
      restored++;
    }
  }
  file.close();
  QFile::remove(journalPath);
  return restored;
}

void WindowManager::start() {
  if (const int n = restoreFromJournal(mJournalPath)) qWarning("wm: restored %d windows hidden by a previous run", n);
  rebuildMonitors();
  if (!qEnvironmentVariableIsSet("WINAKASE_KEEP_TASKBAR")) hideTaskbar();
  readLayouts();
  readToggles();
  reloadTheme();
  scanWindows();
  updateActive(GetForegroundWindow());

  const DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
  mHooks[0] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, winEventProc, 0, 0, flags);
  mHooks[1] = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, winEventProc, 0, 0, flags);
  mHooks[2] = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE, nullptr, winEventProc, 0, 0, flags);
  mHooks[3] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, winEventProc, 0, 0, flags);
  mHooks[5] = SetWinEventHook(EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, winEventProc, 0, 0, flags);
  mHooks[4] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, winEventProc, 0, 0, flags);

  // The windows already open are spread over the monitor's workspaces, a few per
  // workspace, the most recently used on the one shown: a dozen apps in one layout
  // would get tiles smaller than they can shrink to. Bottom of the stack goes in first,
  // so the window on top ends up the most recent split. Where they were is journaled:
  // any exit shows them all again where they were.
  {
    const int perWorkspace = qBound(1, qEnvironmentVariableIsSet("WINAKASE_TILES_PER_WORKSPACE")
                                           ? qEnvironmentVariableIntValue("WINAKASE_TILES_PER_WORKSPACE") : 3, 10);
    QList<HWND> order; // top of the z-order first
    EnumWindows(enumProc, reinterpret_cast<LPARAM>(&order));
    QHash<int, int> placedOnMonitor;
    QList<HWND> toTile;
    for (HWND hwnd : std::as_const(order)) {
      auto it = mWindows.find(hwnd);
      // Minimized ones too: without a taskbar there is nowhere to restore them from.
      if (it == mWindows.end() || it->hiddenByUs || it->unmanageable || it->userFloating || !isTiled(layoutOf(it->workspace)) || !tileableStyle(hwnd)) continue;
      const int mon = monitorOfWorkspace(it->workspace);
      const int n = placedOnMonitor[mon]++;
      const int ws = mMonitors[mon].block * kSlots + 1 + qMin(n / perWorkspace, kSlots - 1);
      if (ws != it->workspace && !isTiled(layoutOf(ws))) continue;
      savePlacement(*it); // before it moves or hides
      it->workspace = ws;
      toTile.prepend(hwnd);
    }
    // Their minimum sizes first, unseen: cloaked for the moment it takes, so the layout
    // fits them in one pass instead of learning each from a refused tile.
    for (HWND hwnd : std::as_const(toTile)) {
      Window& w = mWindows[hwnd];
      if (IsIconic(hwnd) || IsZoomed(hwnd)) continue;
      const bool cloaked = setCloaked(hwnd, true);
      measureMinSize(w);
      if (cloaked && w.workspace == activeOn(monitorOfWorkspace(w.workspace))) {
        w.placing = w.cloakedByUs = w.hiddenByUs = true;
      } else if (cloaked) {
        w.cloakedByUs = w.hiddenByUs = true; // its workspace isn't shown: stays hidden
      }
    }
    QSet<int> touched;
    for (HWND hwnd : std::as_const(toTile)) {
      Window& w = mWindows[hwnd];
      tile(w);
      touched.insert(w.workspace);
      // Minimized ones are restored where they are shown: restoring one and hiding it
      // straight away leaves some apps (Java's AWT) shown minimized later.
      if (w.workspace != activeOn(monitorOfWorkspace(w.workspace))) setShown(w, false);
      else if (IsIconic(hwnd)) ShowWindowAsync(hwnd, SW_SHOWNOACTIVATE);
    }
    writeJournal();
    for (int ws : std::as_const(touched)) {
      if (ws == activeOn(monitorOfWorkspace(ws))) relayout(ws);
    }
    for (HWND hwnd : std::as_const(toTile)) {
      if (mWindows.value(hwnd).placing) showPlaced(hwnd);
    }
    if (touched.size() > 1) qInfo("wm: %d open windows spread over %d workspaces, %d per workspace", int(toTile.size()), int(touched.size()), perWorkspace);
  }

  watchMonitors();
  for (auto& w : mWindows) noteSpot(w);
  qInfo("wm: managing %d windows on %d monitors", int(mWindows.size()), int(mMonitors.size()));
}

int WindowManager::monitorIndexByName(const QString& name) const {
  for (int i = 0; i < mMonitors.size(); i++) {
    if (mMonitors[i].name == name) return i;
  }
  return -1;
}

int WindowManager::monitorOfWorkspace(int id) const {
  if (id < 0) return qBound(0, mSpecialMonitor, qMax(0, int(mMonitors.size()) - 1)); // where it was last shown
  const int block = (id - 1) / kSlots;
  for (int i = 0; i < mMonitors.size(); i++) {
    if (mMonitors[i].block == block) return i;
  }
  return mFocusedMonitor;
}

int WindowManager::activeOn(int monitor) const {
  return monitor >= 0 && monitor < mMonitors.size() ? mMonitors[monitor].activeWorkspace : 1;
}

int WindowManager::monitorIndexOf(HWND hwnd) const {
  RECT r{};
  GetWindowRect(hwnd, &r);
  if (IsIconic(hwnd)) {
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (GetWindowPlacement(hwnd, &wp)) r = wp.rcNormalPosition;
  }
  // The one with most of it, else (it is off screen) the nearest, as MonitorFromWindow.
  const QRect rect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1));
  int best = -1;
  qint64 area = 0, distance = 0;
  const auto live = liveMonitors();
  for (const auto& m : live) {
    const int i = monitorIndexByName(m.name);
    if (i < 0) continue;
    const QRect in = m.full.intersected(rect);
    const qint64 covered = in.isEmpty() ? 0 : qint64(in.width()) * in.height();
    const QPoint gap = m.full.center() - rect.center();
    const qint64 away = qint64(gap.x()) * gap.x() + qint64(gap.y()) * gap.y();
    if (best < 0 || covered > area || (!area && !covered && away < distance)) {
      best = i;
      area = covered;
      distance = away;
    }
  }
  return best >= 0 ? best : mFocusedMonitor;
}

int WindowManager::workspaceOf(HWND hwnd) const {
  auto it = mWindows.constFind(hwnd);
  return it == mWindows.cend() ? 0 : it->workspace;
}

bool WindowManager::isManageable(HWND hwnd) const {
  if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == GetCurrentProcessId()) return false;
  if (GetWindow(hwnd, GW_OWNER)) return false;
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
  if (style & WS_CHILD) return false;
  if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
  if (!(ex & WS_EX_APPWINDOW) && !(style & (WS_CAPTION | WS_THICKFRAME))) {
    // Without any frame it is a game or a player in full screen when it fills a monitor;
    // splash screens don't, and overlays are see-through or topmost.
    if ((ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST)) || !coversMonitor(hwnd)) return false;
  }
  if (isCloaked(hwnd)) return false;
  if (GetWindowTextLengthW(hwnd) == 0) return false;
  // Testing aid: manage only windows whose title, class or program contains
  // WINAKASE_WM_FILTER.
  // Alternatives separated by '|'.
  static const QStringList filters = qEnvironmentVariable("WINAKASE_WM_FILTER").split(QLatin1Char('|'), Qt::SkipEmptyParts);
  if (!filters.isEmpty()) {
    const QString text = windowText(hwnd), cls = windowClass(hwnd), process = processNameOf(hwnd);
    bool match = false;
    for (const QString& f : filters) match = match || text.contains(f) || cls.contains(f) || process.contains(f);
    if (!match) return false;
  }
  static const QStringList shellClasses{QStringLiteral("Progman"), QStringLiteral("WorkerW"),
                                        QStringLiteral("Shell_TrayWnd"), QStringLiteral("Shell_SecondaryTrayWnd"),
                                        QStringLiteral("Windows.UI.Core.CoreWindow")};
  return !shellClasses.contains(windowClass(hwnd));
}

void WindowManager::scanWindows() {
  QList<HWND> all;
  EnumWindows(enumProc, reinterpret_cast<LPARAM>(&all));
  for (HWND hwnd : std::as_const(all)) {
    if (isManageable(hwnd)) manage(hwnd);
  }
  emit windowsChanged();
  emit workspacesChanged();
}

void WindowManager::manage(HWND hwnd) {
  if (mWindows.contains(hwnd)) return;
  Window w;
  w.hwnd = hwnd;
  w.workspace = activeOn(monitorIndexOf(hwnd));
  w.title = windowText(hwnd);
  w.className = windowClass(hwnd);
  w.processName = processNameOf(hwnd);
  applyRules(w);
  mWindows.insert(hwnd, w);
  // Process and class only: titles can carry document names and the like.
  qInfo("wm: manage %s [%s] on workspace %d", qPrintable(w.processName), qPrintable(w.className), w.workspace);
}

// The rules for it, by what it is called now.
void WindowManager::applyRules(Window& w) {
  DWORD pid = 0;
  GetWindowThreadProcessId(w.hwnd, &pid);
  QString path;
  if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
    wchar_t buffer[1024];
    DWORD size = DWORD(std::size(buffer));
    if (QueryFullProcessImageNameW(process, 0, buffer, &size)) path = QString::fromWCharArray(buffer, size);
    CloseHandle(process);
  }
  QString program = w.processName;
  if (program.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) program.chop(4);
  for (const QString& tag : std::as_const(w.rule.tags)) w.tags.removeAll(tag);
  w.rule = mRules.match({program, w.className}, w.title, path);
  w.tags << w.rule.tags;
  w.game = w.tags.contains(QLatin1String("game"));
  if (w.rule.floating) w.userFloating = *w.rule.floating;
  if (w.rule.pin && w.userFloating) w.pinned = true;
}

QStringList WindowManager::loadRules(const QStringList& files) {
  const QStringList problems = mRules.load(files);
  for (const QString& p : problems) qInfo("rules: %s", qPrintable(p));
  relayoutShown();
  refreshBorder();
  return problems;
}

bool WindowManager::coversMonitor(HWND hwnd) const {
  RECT r{};
  if (!GetWindowRect(hwnd, &r)) return false;
  const auto live = liveMonitors();
  return std::any_of(live.cbegin(), live.cend(), [&](const LiveMonitor& m) {
    return r.left <= m.full.left() && r.top <= m.full.top() && r.right > m.full.right() && r.bottom > m.full.bottom();
  });
}

// Where the rules put a floating window that has just opened.
void WindowManager::placeByRule(Window& w) {
  const Ruled& rule = w.rule;
  QRect full, work;
  const int mon = monitorOfWorkspace(w.workspace);
  if (w.tiled || (rule.size.isEmpty() && rule.move.isEmpty() && !rule.center) || !monitorRects(mon, &full, &work)) return;
  const qreal scale = scaleOf(mon);
  const QSize screen(qRound(full.width() / scale), qRound(full.height() / scale));
  RECT r{};
  GetWindowRect(w.hwnd, &r);
  QSize size(r.right - r.left, r.bottom - r.top);
  const QSize before(qRound(size.width() / scale), qRound(size.height() / scale));
  if (!rule.size.isEmpty() && (GetWindowLongPtrW(w.hwnd, GWL_STYLE) & WS_THICKFRAME)) {
    const auto width = Rules::measure(rule.size[0], screen.width(), screen, before), height = Rules::measure(rule.size[1], screen.height(), screen, before);
    if (width && height && *width > 0 && *height > 0) size = QSize(qRound(*width * scale), qRound(*height * scale)).boundedTo(work.size());
  }
  QRect to(QPoint(r.left, r.top), size);
  if (monitorIndexOf(w.hwnd) != mon || rule.center) to.moveCenter(work.center());
  if (!rule.move.isEmpty()) {
    const QSize window(qRound(size.width() / scale), qRound(size.height() / scale));
    const auto x = Rules::measure(rule.move[0], screen.width(), screen, window), y = Rules::measure(rule.move[1], screen.height(), screen, window);
    if (x && y) to.moveTopLeft(full.topLeft() + QPoint(qRound(*x * scale), qRound(*y * scale)));
  }
  to.moveLeft(qBound(work.left(), to.left(), work.right() - to.width() + 1));
  to.moveTop(qBound(work.top(), to.top(), work.bottom() - to.height() + 1));
  SetWindowPos(w.hwnd, nullptr, to.x(), to.y(), to.width(), to.height(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}

// A display took another size. For a game in full screen that is its own doing, and over
// when it ends: the tiles don't go through it.
void WindowManager::displayResized() {
  mPointerIn = {};
  const auto a = mWindows.constFind(mActive);
  if (a != mWindows.cend() && a->game && coversMonitor(mActive)) {
    if (!mGameScreen) mMonitorsChangedAt = QDateTime::currentMSecsSinceEpoch();
    mGameScreen = true;
    return;
  }
  relayoutShown();
}

void WindowManager::gameOver() {
  if (!mGameScreen) return;
  mGameScreen = false;
  QTimer::singleShot(800, this, [this] {
    if (mGameScreen) return;
    placeFloating();
    relayoutShown();
  });
}

// idle_inhibit: the screen stays on, for a game with a controller too, which no key tells of.
void WindowManager::updateInhibit() {
  bool want = false;
  for (const auto& w : std::as_const(mWindows)) {
    if (w.rule.idle.isEmpty() || w.hiddenByUs || IsIconic(w.hwnd)) continue;
    want |= w.rule.idle == QLatin1String("always") || (w.rule.idle == QLatin1String("focus") && w.hwnd == mActive) ||
            (w.rule.idle == QLatin1String("fullscreen") && (w.fullscreen == 1 || coversMonitor(w.hwnd)));
  }
  if (want == mInhibited) return;
  if (!mInhibit) {
    REASON_CONTEXT why{};
    why.Version = POWER_REQUEST_CONTEXT_VERSION;
    why.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    why.Reason.SimpleReasonString = const_cast<LPWSTR>(L"A window's rule keeps the screen on");
    mInhibit = PowerCreateRequest(&why);
    if (mInhibit == INVALID_HANDLE_VALUE) mInhibit = nullptr;
    if (!mInhibit) return;
  }
  if (want ? PowerSetRequest(mInhibit, PowerRequestDisplayRequired) : PowerClearRequest(mInhibit, PowerRequestDisplayRequired)) mInhibited = want;
}

void WindowManager::unmanage(HWND hwnd) {
  auto found = mWindows.find(hwnd);
  if (found == mWindows.end()) return;
  const int workspace = found->workspace;
  const bool tiled = found->tiled;
  untile(*found);
  if (IsWindow(hwnd)) {
    resetFrame(hwnd); // hid itself (to its tray icon): leave no border of ours
    if (found->transparent) setSeeThrough(hwnd, 255, true);
    if (found->topmostByUs) SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    // Cloaked by us on another workspace: uncloak, or its next show would stay invisible.
    if (found->cloakedByUs && !setCloaked(hwnd, false)) mCloakedHidden.insert(hwnd);
  }
  if (found->game) gameOver();
  mWindows.erase(found);
  mFrames.erase(hwnd);
  mSlides.remove(hwnd);
  mMinSize.remove(hwnd);
  mEnforced.remove(hwnd);
  mSettling.remove(hwnd);
  mPlacedAt.remove(hwnd);
  if (tiled) relayout(workspace);
  // Hyprland's close_special_on_empty: its last window gone, nothing holds it open.
  if (workspace < 0 && workspace == mSpecialShown) {
    bool empty = true;
    for (const auto& w : std::as_const(mWindows)) empty &= w.workspace != workspace;
    if (empty) QMetaObject::invokeMethod(this, [this, workspace] { if (mSpecialShown == workspace) dismissSpecial(); }, Qt::QueuedConnection);
  }
  updateFullscreenBar();
  mFocusOrder.removeAll(hwnd);
  if (mDrag.hwnd == hwnd) mDrag = {};
  if (mActive == hwnd) {
    mActive = nullptr;
    emit activeWindowChanged();
  }
  writeJournal();
  emit windowsChanged();
  emit workspacesChanged();
}

void WindowManager::setShown(Window& w, bool shown) {
  if (w.unmanageable) return;
  if (w.group) scheduleGroupBars();
  if (!shown) mFrames.erase(w.hwnd);
  if (shown) {
    if (!w.hiddenByUs || w.scrolledOut || w.groupHidden) return;
    if (!w.cloakedByUs || !setCloaked(w.hwnd, false)) ShowWindowAsync(w.hwnd, SW_SHOWNA);
    w.cloakedByUs = false;
    if (!IsWindowVisible(w.hwnd)) {
      // Its app hid it while it was cloaked, and the hide went unseen: let it go.
      const HWND gone = w.hwnd;
      QTimer::singleShot(0, this, [this, gone] { if (!IsWindowVisible(gone)) unmanage(gone); });
      return;
    }
    // Shown minimized (it was minimized when hidden): a tile is never minimized here.
    if (IsIconic(w.hwnd) && (w.tiled || w.fullscreen)) ShowWindowAsync(w.hwnd, SW_SHOWNOACTIVATE);
    w.hiddenByUs = false;
    // The work area may have changed while it was hidden (bar started, monitor changed).
    // Tiled windows are placed by the layout instead.
    if (!w.tiled && !w.fullscreen) qs::AppBar::fitToWorkArea(reinterpret_cast<quintptr>(w.hwnd));
  } else {
    if (w.hiddenByUs || !IsWindowVisible(w.hwnd)) return;
    if (setCloaked(w.hwnd, true)) {
      w.cloakedByUs = true;
      w.hiddenByUs = true;
      return;
    }
    if (!ShowWindowAsync(w.hwnd, SW_HIDE)) {
      // Typically UIPI: an elevated window a non-elevated WM may not touch.
      w.unmanageable = true;
      qWarning("wm: cannot hide '%s' (%s); leaving it on every workspace", qPrintable(w.title), qPrintable(w.processName));
      return;
    }
    w.hiddenByUs = true;
  }
}

void WindowManager::writeJournal() const {
  QStringList lines, hidden;
  for (const auto& w : mWindows) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w.hwnd, &pid);
    const QString id = QStringLiteral("%1 %2").arg(quintptr(w.hwnd), 0, 16).arg(pid);
    if (w.hasPlacement && (w.tiled || w.fullscreen || w.minimizedTiled)) {
      const RECT& r = w.savedRect;
      const int state = w.savedMinimized ? (w.savedMaximized ? 3 : 2) : (w.savedMaximized ? 1 : 0);
      lines << id + QStringLiteral(" P %1 %2 %3 %4 %5").arg(state).arg(r.left).arg(r.top).arg(r.right).arg(r.bottom);
    }
    if (w.hiddenByUs) hidden << (w.cloakedByUs ? id + QStringLiteral(" C") : id);
    if (w.topmostByUs) lines << id + QStringLiteral(" F");
    if (w.transparent) lines << id + QStringLiteral(" O");
  }
  lines += hidden;
  if (mTaskbarHidden) lines << QStringLiteral("T %1").arg(mTaskbarState);
  if (lines.isEmpty()) {
    QFile::remove(mJournalPath);
    return;
  }
  QDir().mkpath(QFileInfo(mJournalPath).absolutePath());
  QFile file(mJournalPath);
  if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) file.write(lines.join('\n').toUtf8());
}

void WindowManager::restoreAll() {
  // Everything back as it was before the shell: every window shown, and the ones the
  // layout moved at their old place and size (maximized ones maximized again).
  writeJournal();
  restoreFromJournal(mJournalPath);
  for (auto& w : mWindows) {
    w.hiddenByUs = false;
    w.topmostByUs = false;
    w.transparent = false;
    w.alpha = 255;
    if (IsWindow(w.hwnd)) resetFrame(w.hwnd);
  }
  // Windows still hidden by their apps under our cloak: nobody would lift it after us,
  // and their next show would stay invisible. A window can only be uncloaked while
  // shown, so show it off screen for that moment and hide it again where it was.
  for (HWND hwnd : std::as_const(mCloakedHidden)) {
    if (!IsWindow(hwnd) || IsWindowVisible(hwnd)) {
      if (IsWindow(hwnd)) setCloaked(hwnd, false);
      continue;
    }
    RECT r{};
    GetWindowRect(hwnd, &r);
    const UINT flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
    SetWindowPos(hwnd, nullptr, -32000, -32000, 0, 0, flags);
    ShowWindow(hwnd, SW_SHOWNA);
    // The shell makes the window's view as it shows, not at once: try for a moment.
    bool lifted = false;
    for (int attempt = 0; attempt < 25 && !(lifted = setCloaked(hwnd, false)); attempt++) Sleep(20);
    qInfo("wm: cloak lifted from a window its app hides: %s", lifted ? "ok" : "failed");
    ShowWindow(hwnd, SW_HIDE);
    SetWindowPos(hwnd, nullptr, r.left, r.top, 0, 0, flags);
  }
  mCloakedHidden.clear();
  mTaskbarHidden = false;
  mFrames.clear();
  mSlides.clear();
  QFile::remove(mJournalPath);
}

// The window a command acts on: the one Windows has in the foreground right now (what the
// user clicked or typed into), or the managed window that owns it (a dialog of it).
// Not a remembered one: that goes stale whenever an event is missed.
void WindowManager::withTarget(HWND hwnd, const std::function<void()>& command) {
  const HWND outer = mTarget;
  const bool was = mTargeted;
  mTarget = hwnd;
  mTargeted = true;
  command();
  mTarget = outer;
  mTargeted = was;
}

HWND WindowManager::target() {
  if (mTargeted) return mWindows.contains(mTarget) && IsWindow(mTarget) ? mTarget : nullptr;
  HWND fg = GetForegroundWindow();
  if (!fg) return nullptr;
  if (!mWindows.contains(fg)) {
    HWND root = GetAncestor(fg, GA_ROOTOWNER);
    if (root && mWindows.contains(root)) fg = root;
    else if (isManageable(fg)) manage(fg);
    else return nullptr;
  }
  if (fg != mActive) updateActive(fg);
  return fg;
}

bool takeForeground(HWND hwnd) {
  if (!hwnd || !IsWindow(hwnd)) return false;
  // Windows only lets the foreground thread hand out focus; borrow its input state.
  const DWORD foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
  const DWORD ownThread = GetCurrentThreadId();
  const bool attached = foregroundThread && foregroundThread != ownThread && AttachThreadInput(ownThread, foregroundThread, TRUE);
  if (!SetForegroundWindow(hwnd)) {
    // Windows hands focus only to a process that had the last input. A tap of an
    // unassigned key (0xE8, marked as ours so the hotkey hook lets it pass) counts.
    INPUT taps[2] = {};
    for (auto& in : taps) {
      in.type = INPUT_KEYBOARD;
      in.ki.wVk = 0xE8;
      in.ki.dwExtraInfo = 0x574E4B53;
    }
    taps[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, taps, sizeof(INPUT));
    SetForegroundWindow(hwnd);
  }
  BringWindowToTop(hwnd);
  if (attached) AttachThreadInput(ownThread, foregroundThread, FALSE);
  return GetForegroundWindow() == hwnd;
}

void WindowManager::activate(HWND hwnd) {
  if (!hwnd || !IsWindow(hwnd)) return;
  takeForeground(hwnd);
  // The WinEvent hook skips events our own process causes, this one included.
  if (GetForegroundWindow() == hwnd) updateActive(hwnd);
  else qInfo("wm: activate: %s did not come to the foreground (%s has it)", qPrintable(windowClass(hwnd)), qPrintable(processNameOf(GetForegroundWindow())));
}

void WindowManager::focusWindow(HWND hwnd) {
  auto it = mWindows.constFind(hwnd);
  if (it != mWindows.cend() && it->workspace > 0) {
    const int monitor = monitorOfWorkspace(it->workspace);
    if (monitor < 0 || monitor >= mMonitors.size() || mMonitors[monitor].activeWorkspace != it->workspace) focusWorkspace(it->workspace);
  }
  activate(hwnd);
}

// Diagnostics: visible top-level windows of other processes that stay on screen after a
// switch because we don't manage them (owned popups, tool windows, cloaked apps, ...).
void WindowManager::logLeftovers(int id) {
  struct Ctx {
    WindowManager* self;
    QStringList found;
  } ctx{this, {}};
  EnumWindows(
      [](HWND hwnd, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || c->self->mWindows.contains(hwnd)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == GetCurrentProcessId()) return TRUE;
        BOOL cloaked = FALSE;
        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) return TRUE;
        RECT r{};
        GetWindowRect(hwnd, &r);
        if (r.right - r.left < 8 || r.bottom - r.top < 8) return TRUE;
        const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        c->found << QStringLiteral("%1 [%2] %3x%4%5%6")
                        .arg(processNameOf(hwnd), windowClass(hwnd))
                        .arg(r.right - r.left)
                        .arg(r.bottom - r.top)
                        .arg(GetWindow(hwnd, GW_OWNER) ? QStringLiteral(" owned") : QString())
                        .arg(ex & WS_EX_TOOLWINDOW ? QStringLiteral(" tool") : QString());
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&ctx));
  qInfo("wm: workspace %d: %d unmanaged window(s) still visible: %s", id, int(ctx.found.size()), qPrintable(ctx.found.join(QStringLiteral("; "))));
}

void WindowManager::focusWorkspace(int id) {
  if (id < 1 || mMonitors.isEmpty()) return;
  const int mon = monitorOfWorkspace(id);
  Monitor& m = mMonitors[mon];
  mFocusedMonitor = mon;
  if (m.activeWorkspace != id) {
    if (mSpecialShown) hideSpecial(); // hide_special_on_workspace_change
    mSwitching = true;
    const int old = m.activeWorkspace;
    for (auto& w : mWindows)
      if (w.pinned && w.workspace == old) w.workspace = id; // comes along
    // Lay it out while still hidden, then show the new workspace before hiding the old
    // one, so the screen is never empty in between.
    relayout(id);
    for (auto& w : mWindows) {
      if (w.workspace == id) setShown(w, true);
    }
    for (auto& w : mWindows) {
      if (w.workspace == old) setShown(w, false);
    }
    m.previousWorkspace = old;
    m.activeWorkspace = id;
    writeJournal();
    // Windows that were minimized come back on their own time: place them once they have.
    QTimer::singleShot(250, this, [this, id] { relayout(id); });
    QTimer::singleShot(300, this, [this] { mSwitching = false; });
    QTimer::singleShot(400, this, [this, id] { logLeftovers(id); });
  }
  HWND target = nullptr;
  for (HWND hwnd : std::as_const(mFocusOrder)) {
    if (workspaceOf(hwnd) == id && !mWindows.value(hwnd).pinned) {
      target = hwnd;
      break;
    }
  }
  if (!target) {
    for (const auto& w : mWindows) {
      if (w.workspace == id) target = w.hwnd;
    }
  }
  activate(target);
  if (!target) {
    // Nothing to focus: Windows raises its desktop over the wallpaper. Now and once it has.
    qs::AppBar::sinkToDesktop();
    QTimer::singleShot(200, this, [] { qs::AppBar::sinkToDesktop(); });
  }
  refreshBorder();
  updateFullscreenBar();
  emit workspacesChanged();
  emit monitorsChanged();
  emit rawEvent(QStringLiteral("workspace"), QString::number(id));
  emit rawEvent(QStringLiteral("focusedmon"), m.name + QLatin1Char(',') + QString::number(id));
}

void WindowManager::focusSlot(int slot, int monitor) {
  if (mMonitors.isEmpty()) return;
  const int mon = monitor >= 0 && monitor < mMonitors.size() ? monitor : mFocusedMonitor;
  focusWorkspace(mMonitors[mon].block * kSlots + qBound(1, slot, kSlots));
}

void WindowManager::focusRelative(int delta) {
  if (mMonitors.isEmpty()) return;
  const Monitor& m = mMonitors[mFocusedMonitor];
  QList<int> ids{m.activeWorkspace};
  for (const auto& w : mWindows) {
    if ((w.workspace - 1) / kSlots == m.block && !ids.contains(w.workspace)) ids << w.workspace;
  }
  std::sort(ids.begin(), ids.end());
  const int at = int(ids.indexOf(m.activeWorkspace));
  focusWorkspace(ids[(at + delta + ids.size()) % ids.size()]);
}

void WindowManager::focusPreviousOnMonitor() {
  if (mMonitors.isEmpty()) return;
  const int prev = mMonitors[mFocusedMonitor].previousWorkspace;
  if (prev > 0) focusWorkspace(prev);
}

void WindowManager::moveActiveToWorkspace(int id, bool follow) {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || id < 1) return;
  Window& w = *it;
  const int from = monitorIndexOf(w.hwnd);
  const int to = monitorOfWorkspace(id);
  QRect src, dst, work;
  if (from != to && monitorRects(from, &src, nullptr) && monitorRects(to, &dst, &work)) {
    // The same place on the other monitor, as far as it has room for it.
    RECT r;
    GetWindowRect(w.hwnd, &r);
    const int width = r.right - r.left, height = r.bottom - r.top;
    const int x = qBound(work.left(), dst.left() + int(r.left) - src.left(), qMax(work.left(), work.right() - width + 1));
    const int y = qBound(work.top(), dst.top() + int(r.top) - src.top(), qMax(work.top(), work.bottom() - height + 1));
    SetWindowPos(w.hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  }
  const int fromWorkspace = w.workspace;
  const bool wasTiled = w.tiled;
  untile(w);
  w.workspace = id;
  // From the dock it comes back as it was: tiled or floating.
  const bool fromDock = fromWorkspace < 0 && mSpecialIds.key(fromWorkspace) == QLatin1String("minimized");
  if (wasTiled || (!fromDock && isTiled(layoutOf(id)) && shouldTile(w.hwnd))) tile(w);
  if (wasTiled) relayout(fromWorkspace);
  relayout(id);
  if (follow) {
    focusWorkspace(id);
    activate(w.hwnd);
  } else if (activeOn(to) != id) {
    setShown(w, false);
    writeJournal();
  }
  emit windowsChanged();
  emit workspacesChanged();
  emit rawEvent(QStringLiteral("movewindow"), QStringLiteral("%1,%2").arg(quintptr(w.hwnd), 0, 16).arg(id));
}

// ---------------------------------------------------------------- monitors

// The nearest monitor whose centre lies that way from this one's.
int WindowManager::monitorInDirection(int from, QChar dir) const {
  QRect here;
  if (!monitorRects(from, &here, nullptr)) return -1;
  int best = -1;
  qint64 bestDistance = 0;
  for (int i = 0; i < mMonitors.size(); i++) {
    QRect r;
    if (i == from || !monitorRects(i, &r, nullptr)) continue;
    const QPoint d = r.center() - here.center();
    const bool way = (dir == QLatin1Char('l') && d.x() < 0 && qAbs(d.x()) >= qAbs(d.y())) ||
                     (dir == QLatin1Char('r') && d.x() > 0 && qAbs(d.x()) >= qAbs(d.y())) ||
                     (dir == QLatin1Char('u') && d.y() < 0 && qAbs(d.y()) >= qAbs(d.x())) ||
                     (dir == QLatin1Char('d') && d.y() > 0 && qAbs(d.y()) >= qAbs(d.x()));
    const qint64 distance = qint64(d.x()) * d.x() + qint64(d.y()) * d.y();
    if (way && (best < 0 || distance < bestDistance)) {
      best = i;
      bestDistance = distance;
    }
  }
  return best;
}

void WindowManager::focusMonitorRelative(int delta) {
  if (mMonitors.size() < 2) return;
  const int to = (mFocusedMonitor + delta + int(mMonitors.size())) % int(mMonitors.size());
  focusWorkspace(mMonitors[to].activeWorkspace);
  // The pointer goes along, as Hyprland warps it: else following the mouse takes
  // the focus straight back.
  QRect r;
  if (monitorRects(to, &r, nullptr)) SetCursorPos(r.center().x(), r.center().y());
}

void WindowManager::moveActiveToMonitor(QChar dir) {
  if (mMonitors.isEmpty()) return;
  const int to = monitorInDirection(mFocusedMonitor, dir);
  if (to < 0) return;
  moveActiveToWorkspace(mMonitors[to].activeWorkspace, true);
}

// The shown workspace's windows go to a free workspace of the monitor that way, shown
// there: the workspace moves, as far as per-monitor workspaces let it.
void WindowManager::moveWorkspaceToMonitor(QChar dir) {
  if (mMonitors.isEmpty()) return;
  const int from = mFocusedMonitor;
  const int to = monitorInDirection(from, dir);
  if (to < 0) return;
  const int source = mMonitors[from].activeWorkspace;
  const int target = freeWorkspace(to, mMonitors[to].activeWorkspace);
  if (!target) return;
  QList<HWND> moving;
  for (const auto& w : std::as_const(mWindows)) if (w.workspace == source) moving << w.hwnd;
  if (moving.isEmpty()) return;
  for (HWND hwnd : std::as_const(moving)) {
    auto it = mWindows.find(hwnd);
    const bool wasTiled = it->tiled;
    untile(*it);
    it->workspace = target;
    if (wasTiled) tile(*it);
    setShown(*it, false); // shown again with the workspace
  }
  focusWorkspace(target);
  relayout(target);
  writeJournal();
  emit windowsChanged();
  emit workspacesChanged();
}

// ---------------------------------------------------------------- cycling

void WindowManager::cycleWindows(bool next) {
  if (mMonitors.isEmpty()) return;
  const int ws = mSpecialShown && monitorOfWorkspace(mSpecialShown) == mFocusedMonitor && workspaceOf(mActive) == mSpecialShown
                     ? mSpecialShown
                     : mMonitors[mFocusedMonitor].activeWorkspace;
  // Tiles in the layout's order, then the floating ones: a stable round.
  QList<HWND> order;
  if (auto tree = mTrees.find(ws); tree != mTrees.end()) order = tree->second->windows();
  QList<HWND> floating;
  for (const auto& w : std::as_const(mWindows)) {
    if (w.workspace == ws && !w.tiled && !w.hiddenByUs && !w.unmanageable && !IsIconic(w.hwnd)) floating << w.hwnd;
  }
  std::sort(floating.begin(), floating.end());
  order += floating;
  if (order.isEmpty()) return;
  const int at = int(order.indexOf(mActive));
  const int n = int(order.size());
  const int to = at < 0 ? 0 : (at + (next ? 1 : -1) + n) % n;
  activate(order[to]);
  SetWindowPos(order[to], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// ---------------------------------------------------------------- special workspaces

int WindowManager::specialId(const QString& name) {
  auto it = mSpecialIds.constFind(name);
  if (it != mSpecialIds.cend()) return *it;
  const int id = -1 - int(mSpecialIds.size());
  mSpecialIds.insert(name, id);
  return id;
}

namespace {

// Hyprland's dim_special, which Omarchy sets to 0.6: the workspace beneath an open special
// workspace darkens, so even an empty one shows. A click on the dim closes it.
LRESULT CALLBACK dimProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    FillRect(dc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    EndPaint(hwnd, &ps);
    return 0;
  }
  case WM_ERASEBKGND: return 1;
  case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
  case WM_LBUTTONDOWN:
  case WM_RBUTTONDOWN:
  case WM_MBUTTONDOWN:
    if (auto* wm = WindowManager::instance()) QMetaObject::invokeMethod(wm, [wm] { wm->dismissSpecial(); }, Qt::QueuedConnection);
    return 0;
  default: return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

} // namespace

void WindowManager::showDim() {
  QRect work;
  if (!monitorRects(mSpecialMonitor, nullptr, &work)) return;
  if (!mDim) {
    static const bool registered = [] {
      WNDCLASSEXW wc{};
      wc.cbSize = sizeof(wc);
      wc.lpfnWndProc = dimProc;
      wc.hInstance = GetModuleHandleW(nullptr);
      wc.lpszClassName = L"WinakaseSpecialDim";
      wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
      return RegisterClassExW(&wc) != 0;
    }();
    if (!registered) return;
    mDim = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"WinakaseSpecialDim", L"winakase-dim", WS_POPUP, 0, 0, 1, 1,
                           nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!mDim) return;
    SetLayeredWindowAttributes(mDim, 0, BYTE(0.6 * 255), LWA_ALPHA);
  }
  SetWindowPos(mDim, HWND_TOP, work.x(), work.y(), work.width(), work.height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void WindowManager::dismissSpecial() {
  if (!mSpecialShown) return;
  hideSpecial();
  focusWorkspace(mMonitors[mFocusedMonitor].activeWorkspace);
}

void WindowManager::hideSpecial() {
  const int id = mSpecialShown;
  if (!id) return;
  mSpecialShown = 0;
  if (mDim) ShowWindow(mDim, SW_HIDE);
  for (auto& w : mWindows) {
    if (w.workspace == id) setShown(w, false);
  }
  writeJournal();
  emit rawEvent(QStringLiteral("activespecial"), QStringLiteral(",") + mMonitors.value(mSpecialMonitor).name);
}

void WindowManager::toggleSpecial(const QString& name) {
  if (mMonitors.isEmpty()) return;
  const int id = specialId(name);
  int count = 0;
  for (const auto& w : std::as_const(mWindows)) count += w.workspace == id;
  qInfo("wm: special:%s %s (%d windows)", qPrintable(name), mSpecialShown == id ? "hidden" : "shown", count);
  if (mSpecialShown == id) {
    hideSpecial();
    // Back to the workspace underneath.
    focusWorkspace(mMonitors[mFocusedMonitor].activeWorkspace);
    return;
  }
  hideSpecial();
  mSpecialMonitor = mFocusedMonitor;
  mSpecialShown = id;
  relayout(id);
  showDim(); // under the special workspace's windows, raised next
  HWND top = nullptr;
  for (auto& w : mWindows) {
    if (w.workspace != id) continue;
    setShown(w, true);
    SetWindowPos(w.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  for (HWND hwnd : std::as_const(mFocusOrder)) {
    if (workspaceOf(hwnd) == id) {
      top = hwnd;
      break;
    }
  }
  // One that came while it was closed never had the focus.
  for (auto w = mWindows.cbegin(); !top && w != mWindows.cend(); ++w)
    if (w->workspace == id) top = w->hwnd;
  if (top) activate(top);
  if (mConsoleSeed.hasExpired()) seedConsole();
  emit rawEvent(QStringLiteral("activespecial"), QStringLiteral("special:%1,%2").arg(name, mMonitors[mSpecialMonitor].name));
}

bool WindowManager::seedConsole() {
  if (!mSpecialShown || !isConsole(mSpecialShown)) return false;
  for (const auto& w : std::as_const(mWindows))
    if (w.workspace == mSpecialShown) return false;
  mConsoleSeed = QDeadlineTimer(15000);
  emit consoleEmpty();
  return true;
}

void WindowManager::moveActiveToSpecial(const QString& name, bool follow) {
  auto it = mWindows.find(target());
  if (it == mWindows.end()) return;
  const int id = specialId(name);
  Window& w = *it;
  qInfo("wm: %s to special:%s", qPrintable(w.className), qPrintable(name));
  const int from = w.workspace;
  if (from == id) return;
  const bool wasTiled = w.tiled;
  untile(w);
  w.fullscreen = 0;
  w.workspace = id;
  // Minimized, it stays what it was, to come back the same.
  if (name == QLatin1String("minimized") ? wasTiled : shouldTile(w.hwnd)) tile(w);
  if (wasTiled) relayout(from);
  if (mSpecialShown == id) {
    relayout(id);
  } else if (follow) {
    toggleSpecial(name);
  } else {
    setShown(w, false);
    // The workspace it left gets the focus.
    if (HWND next = lastFocusedTiled(from, w.hwnd)) activate(next);
  }
  writeJournal();
  emit windowsChanged();
  emit workspacesChanged();
}

void WindowManager::moveActiveToSlot(int slot, bool follow) {
  if (mMonitors.isEmpty()) return;
  moveActiveToWorkspace(mMonitors[mFocusedMonitor].block * kSlots + qBound(1, slot, kSlots), follow);
}

void WindowManager::updateActive(HWND hwnd) {
  auto it = mWindows.find(hwnd);
  if (it == mWindows.end()) return;
  mFocusOrder.removeAll(hwnd);
  mFocusOrder.prepend(hwnd);
  mFocusedMonitor = monitorIndexOf(hwnd);
  // Something activated a window on a hidden workspace (a notification, a link):
  // follow it, like Hyprland's focus_on_activate.
  if (!mSwitching && it->workspace < 0 && it->workspace != mSpecialShown) {
    const QString name = mSpecialIds.key(it->workspace);
    if (name == QLatin1String("minimized")) {
      // Its app or a notification brought it up: back to the workspace in front.
      QTimer::singleShot(0, this, [this, hwnd] { withTarget(hwnd, [this] { moveActiveToWorkspace(activeWorkspace(), true); }); });
    } else if (!name.isEmpty()) toggleSpecial(name);
  } else if (!mSwitching && it->workspace > 0 && it->workspace != activeOn(monitorOfWorkspace(it->workspace))) {
    focusWorkspace(it->workspace);
  }
  if (!it->game) gameOver();
  if (mActive != hwnd) {
    mActive = hwnd;
    it->title = windowText(hwnd);
    emit activeWindowChanged();
    emit rawEvent(QStringLiteral("activewindow"), it->className + QLatin1Char(',') + it->title);
  }
  // A group's hidden window activated (Alt+Tab, a notification): the group shows it.
  if (it->group && it->groupHidden) {
    const int group = it->group;
    QTimer::singleShot(0, this, [this, group, hwnd] { showInGroup(group, hwnd); });
  }
  if (it->tiled && !it->fullscreen) {
    raiseFloating(it->workspace);
    // Scrolling: focus by mouse or Alt+Tab brings the column whole into view too.
    int gap = 0;
    const QRect area = tilingArea(it->workspace, &gap);
    if (!area.isEmpty() && tiler(it->workspace).reveal(hwnd, area, gap)) relayout(it->workspace);
  }
  refreshBorder();
  updateInhibit();
  emit monitorsChanged();
}

// Hyprland keeps floating windows above tiled ones: a dialog doesn't go under its app's
// tile when the tile is clicked. Not over a full-screen tile.
void WindowManager::raiseFloating(int workspace) {
  for (auto w = mWindows.cbegin(); w != mWindows.cend(); ++w) {
    if (w->workspace != workspace || w->tiled || w->hiddenByUs || w->fullscreen || !IsWindowVisible(w->hwnd) || IsIconic(w->hwnd)) continue;
    SetWindowPos(w->hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  }
}

// Hyprland draws floating windows in a layer over the tiles, whatever has the focus.
// Windows has one such layer, the topmost band, and keeps it itself: a floating window
// of a tiled workspace on screen is in it, and leaves it when its workspace is hidden,
// it is tiled, minimized or full screen, a special workspace covers it, or the shell
// ends (the journal takes it out after a crash). Windows their app made topmost are
// left alone.
void WindowManager::updateFloatingLayer() {
  bool changed = false;
  for (auto& w : mWindows) {
    if (!IsWindow(w.hwnd)) continue;
    const int shown = w.workspace > 0 ? activeOn(monitorOfWorkspace(w.workspace)) : mSpecialShown;
    const bool want = !w.tiled && !w.unmanageable && !w.game && !w.hiddenByUs && !w.placing && !w.fullscreen && w.workspace == shown &&
                      (!mSpecialShown || w.workspace == mSpecialShown) && isTiled(layoutOf(w.workspace)) &&
                      IsWindowVisible(w.hwnd) && !IsIconic(w.hwnd);
    if (want == w.topmostByUs) continue;
    if (want && (GetWindowLongPtrW(w.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST)) continue; // its app's own
    SetWindowPos(w.hwnd, want ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    w.topmostByUs = want;
    changed = true;
  }
  if (changed) writeJournal();
  refreshBorder();
}

void WindowManager::onWinEvent(DWORD event, HWND hwnd) {
  switch (event) {
  case EVENT_OBJECT_LOCATIONCHANGE: {
    auto it = mWindows.find(hwnd);
    if (it != mWindows.end()) {
      frameWindow(*it);
      noteSpot(*it);
    }
    if (it == mWindows.end() || !it->tiled || it->hiddenByUs || it->inMoveSize || mDrag.hwnd == hwnd) break;
    mSettling.insert(hwnd);
    mSettleTimer->start(); // restarts: judged once moves stop
    break;
  }
  case EVENT_SYSTEM_MOVESIZESTART: {
    auto it = mWindows.find(hwnd);
    if (it != mWindows.end()) it->inMoveSize = true;
    break;
  }
  case EVENT_OBJECT_SHOW: {
    if (mTaskbarHidden) rehideTaskbar(hwnd);
    if (mCloakedHidden.remove(hwnd)) {
      // Shown again by its app, still under our cloak: lift it, then take it in.
      setCloaked(hwnd, false);
      if (!mWindows.contains(hwnd) && isManageable(hwnd)) newWindow(hwnd);
      break;
    }
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end()) {
      if (isManageable(hwnd)) newWindow(hwnd);
    } else if (it->hiddenByUs && !mSwitching) {
      // The app showed itself again (e.g. restored from its tray icon): it lands here.
      it->hiddenByUs = false;
      it->workspace = activeOn(monitorIndexOf(hwnd));
      writeJournal();
      emit workspacesChanged();
    }
    break;
  }
  case EVENT_OBJECT_UNCLOAKED: {
    // Store apps' frames show cloaked and untitled, and come out once the app is up: a
    // new window only now.
    if (!mWindows.contains(hwnd)) {
      if (isManageable(hwnd)) newWindow(hwnd);
      break;
    }
    // Uncloaked by someone else (Explorer restarted, a virtual desktop switch): the
    // window is on screen again, so it belongs to the workspace shown there.
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end() || !it->cloakedByUs || mSwitching) break;
    QTimer::singleShot(50, this, [this, hwnd] {
      auto w = mWindows.find(hwnd);
      if (w == mWindows.end() || !w->cloakedByUs || isCloaked(hwnd)) return;
      w->cloakedByUs = false;
      w->hiddenByUs = false;
      w->workspace = activeOn(monitorIndexOf(hwnd));
      qInfo("wm: %s was uncloaked by someone else: it joins workspace %d", qPrintable(w->processName), w->workspace);
      writeJournal();
      emit workspacesChanged();
    });
    break;
  }
  case EVENT_OBJECT_HIDE: {
    auto it = mWindows.find(hwnd);
    // Hid itself (e.g. to its tray icon). A window we cloaked can still be hidden by its
    // app, and stays hidden when its workspace comes back: keeping it would leave an
    // empty tile there, and its next show would land wherever the user is then.
    if (it != mWindows.end() && (!it->hiddenByUs || it->cloakedByUs)) unmanage(hwnd);
    break;
  }
  case EVENT_OBJECT_DESTROY:
    mCloakedHidden.remove(hwnd);
    unmanage(hwnd);
    break;
  case EVENT_SYSTEM_FOREGROUND:
    if (const QString cls = windowClass(hwnd); cls == QLatin1String("Progman") || cls == QLatin1String("WorkerW")) {
      // The desktop comes up when a workspace has no window to activate, and activating
      // raises it over the shell's wallpaper. Put it back underneath.
      QTimer::singleShot(0, this, [] { qs::AppBar::sinkToDesktop(); });
    }
    if (!mWindows.contains(hwnd) && isManageable(hwnd)) newWindow(hwnd);
    updateActive(hwnd);
    break;
  case EVENT_SYSTEM_MOVESIZEEND: {
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end()) break;
    it->inMoveSize = false;
    const int mon = monitorIndexOf(hwnd);
    if (monitorOfWorkspace(it->workspace) != mon) {
      // Dragged to another monitor: join what it shows.
      const int from = it->workspace;
      const bool wasTiled = it->tiled;
      untile(*it);
      it->workspace = activeOn(mon);
      if (wasTiled) {
        tile(*it);
        relayout(from);
        relayout(it->workspace);
      }
      emit workspacesChanged();
    } else if (it->tiled && !it->fullscreen) {
      afterUserMoveSize(*it);
    }
    break;
  }
  case EVENT_SYSTEM_MINIMIZESTART: {
    // Hyprland has no minimize, and without a taskbar a minimized window is hard to
    // find again: a managed window that minimizes comes straight back.
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end() || it->hiddenByUs || qEnvironmentVariableIsSet("WINAKASE_ALLOW_MINIMIZE")) break;
    // A game in full screen minimizes itself when it loses the focus; its workspace, the
    // dock or Alt+Tab brings it back.
    if (it->game) break;
    ShowWindowAsync(hwnd, SW_RESTORE);
    break;
  }
  case EVENT_SYSTEM_MINIMIZEEND: {
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end()) break;
    if (it->tiled) {
      QTimer::singleShot(100, this, [this, ws = it->workspace] { relayout(ws); });
      break;
    }
    if (it->userFloating || !isTiled(layoutOf(it->workspace)) || !tileableStyle(hwnd)) break;
    tile(*it);
    QTimer::singleShot(100, this, [this, ws = it->workspace] { relayout(ws); });
    break;
  }
  default:
    break;
  }
}

} // namespace winakase::wm

// ---------------------------------------------------------------- tiling

namespace winakase::wm {
namespace {


// Puts a window's visible bounds at `rect` (physical pixels). Asynchronous, so an app
// that hangs cannot hang the shell. False when the window had to leave a maximized or
// minimized state first, which it does on its own time: place it again shortly.
bool placeVisible(HWND hwnd, const QRect& rect, const std::function<bool(QPoint)>& slides = {}) {
  if (IsZoomed(hwnd) || IsIconic(hwnd)) {
    ShowWindowAsync(hwnd, SW_SHOWNOACTIVATE);
    return false;
  }
  RECT wr{}, fr{};
  GetWindowRect(hwnd, &wr);
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &fr, sizeof(fr)))) fr = wr;
  const int l = fr.left - wr.left, t = fr.top - wr.top, r = wr.right - fr.right, b = wr.bottom - fr.bottom;
  const UINT stay = slides && slides(QPoint(rect.x() - l, rect.y() - t)) ? SWP_NOMOVE : 0;
  SetWindowPos(hwnd, nullptr, rect.x() - l, rect.y() - t, rect.width() + l + r, rect.height() + t + b,
               stay | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
  return true;
}

QRect toQRect(const RECT& r) { return QRect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1)); }

} // namespace

bool WindowManager::monitorRects(int monitor, QRect* full, QRect* work) const {
  if (monitor < 0 || monitor >= mMonitors.size()) return false;
  const auto live = liveMonitors();
  const auto m = std::find_if(live.cbegin(), live.cend(), [&](const LiveMonitor& l) { return l.name == mMonitors[monitor].name; });
  if (m == live.cend()) return false;
  if (full) *full = m->full;
  // Without the bar's reserved edge, even before Windows has applied it.
  if (work) *work = qs::AppBar::clampToBars(m->full, m->work);
  return true;
}

qreal WindowManager::scaleOf(int monitor) const {
  if (monitor < 0 || monitor >= mMonitors.size()) return 1.0;
  if (!mMonitors[monitor].screen) {
    for (const auto& l : liveMonitors()) {
      UINT x = 0, y = 0;
      if (l.name == mMonitors[monitor].name && l.handle && SUCCEEDED(GetDpiForMonitor(l.handle, MDT_EFFECTIVE_DPI, &x, &y))) return x / 96.0;
    }
    return 1.0;
  }
  return mMonitors[monitor].screen->devicePixelRatio();
}

QRect WindowManager::tilingArea(int workspace, int* gap) const {
  const int mon = monitorOfWorkspace(workspace);
  QRect work;
  if (!monitorRects(mon, nullptr, &work)) return {};
  const qreal scale = scaleOf(mon);
  const int out = mNoGaps ? 0 : qRound(mRules.look().gapsOut * scale);
  // Hyprland's gaps_in pads every window, so two neighbours sit 2 * gaps_in apart.
  if (gap) *gap = mNoGaps ? 0 : 2 * qRound(mRules.look().gapsIn * scale);
  if (isConsole(workspace)) {
    // Omarchy's qconsole.lua: the upper half of the work area, flush with its top; one
    // window alone is a panel in the middle, twice as wide as it is tall.
    if (gap) *gap = 0;
    const auto tree = mTrees.find(workspace);
    const bool alone = tree == mTrees.end() || tree->second->windows().size() <= 1;
    const int tall = work.height() / 2;
    const int wide = alone ? qMin(work.width(), tall * 2) : work.width();
    return QRect(work.x() + (work.width() - wide) / 2, work.y(), wide, tall);
  }
  return work.adjusted(out, out, -out, -out);
}

Tiler& WindowManager::tiler(int workspace) {
  auto& slot = mTrees[workspace];
  if (!slot) {
    if (layoutOf(workspace) == QLatin1String("scrolling")) slot = std::make_unique<Scrolling>(0.49); // Omarchy's column_width
    else slot = std::make_unique<Dwindle>();
  }
  return *slot;
}

QString WindowManager::layoutOf(int workspace) const {
  return mLayouts.value(workspace, mDefaultLayout);
}

bool WindowManager::tileableStyle(HWND hwnd) const {
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  return (style & WS_THICKFRAME) && (style & WS_MAXIMIZEBOX);
}

bool WindowManager::shouldTile(HWND hwnd) const {
  if (const auto w = mWindows.constFind(hwnd); w != mWindows.cend()) {
    if (w->userFloating) return false;
    if (w->rule.floating && (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME)) return !IsIconic(hwnd); // a rule tiles it
  }
  // Windows that can be resized and maximized tile; fixed-size ones (dialogs, tool
  // panels, installers) float, like Hyprland's float rules for dialogs.
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  return (style & WS_THICKFRAME) && (style & WS_MAXIMIZEBOX) && !IsIconic(hwnd) && !isDialog(hwnd);
}

// An app's dialog that isn't owned by its window (owned ones aren't managed at all):
// it floats where the app put it, over the tiles, and the layout doesn't move for it.
// Opening settings must not reshuffle the workspace.
bool WindowManager::isDialog(HWND hwnd) const {
  if (windowClass(hwnd) == QLatin1String("#32770")) return true; // the system dialog class
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
  if (ex & WS_EX_DLGMODALFRAME) return true;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  // Modal: another window of its app is disabled while it is up.
  struct Ctx {
    HWND self;
    DWORD pid;
    bool disabledSibling = false;
    bool sibling = false;
  } ctx{hwnd, pid};
  EnumWindows(
      [](HWND other, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (other == c->self || !IsWindowVisible(other) || GetWindow(other, GW_OWNER)) return TRUE;
        DWORD otherPid = 0;
        GetWindowThreadProcessId(other, &otherPid);
        if (otherPid != c->pid || GetWindowTextLengthW(other) == 0) return TRUE;
        c->sibling = true;
        if (!IsWindowEnabled(other)) c->disabledSibling = true;
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&ctx));
  if (ctx.disabledSibling) return true;
  // A second window of an app that can't be minimized is its dialog (main windows
  // always have the button; settings, properties and pickers usually don't).
  return ctx.sibling && !(style & WS_MINIMIZEBOX);
}

HWND WindowManager::lastFocusedTiled(int workspace, HWND except) const {
  for (HWND hwnd : mFocusOrder) {
    if (hwnd == except) continue;
    auto it = mWindows.constFind(hwnd);
    if (it != mWindows.cend() && it->workspace == workspace && it->tiled) return hwnd;
  }
  return nullptr;
}

void WindowManager::tile(Window& w) {
  if (w.tiled) return;
  savePlacement(w);
  int gap = 0;
  const QRect area = tilingArea(w.workspace, &gap);
  tiler(w.workspace).insert(w.hwnd, lastFocusedTiled(w.workspace, w.hwnd), area, gap);
  w.tiled = true;
  setSquareCorners(w.hwnd, true);
  writeJournal();
}

// Where the window was before the layout first moved it, to put it back on exit.
void WindowManager::savePlacement(Window& w) {
  if (w.hasPlacement) return;
  if (IsIconic(w.hwnd)) {
    // A minimized window's rectangle is off screen: keep the one it restores to, in
    // screen coordinates (placement rectangles are relative to the work area).
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(w.hwnd, &wp)) return;
    RECT r = wp.rcNormalPosition;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
      OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    w.savedRect = r;
    w.savedMinimized = true;
    w.savedMaximized = (wp.flags & WPF_RESTORETOMAXIMIZED) != 0;
    w.hasPlacement = true;
    return;
  }
  w.savedMaximized = IsZoomed(w.hwnd);
  w.hasPlacement = GetWindowRect(w.hwnd, &w.savedRect);
}

void WindowManager::relayoutShown() {
  for (int i = 0; i < mMonitors.size(); i++) relayout(mMonitors[i].activeWorkspace);
}

void WindowManager::untile(Window& w) {
  if (!w.tiled) return;
  if (w.group) {
    const bool wasHidden = w.groupHidden;
    if (!leaveGroup(w)) {
      // Not in the layout itself (the group showed another window, or shows one now).
      w.tiled = false;
      if (IsWindow(w.hwnd)) setSquareCorners(w.hwnd, false);
      if (wasHidden && w.workspace == activeOn(monitorOfWorkspace(w.workspace))) setShown(w, true);
      return;
    }
  }
  auto it = mTrees.find(w.workspace);
  if (it != mTrees.end()) it->second->remove(w.hwnd);
  w.tiled = false;
  if (w.scrolledOut) {
    // Out of the strip: back in view if its workspace is.
    w.scrolledOut = false;
    if (w.workspace == activeOn(monitorOfWorkspace(w.workspace))) setShown(w, true);
    writeJournal();
  }
  if (IsWindow(w.hwnd)) setSquareCorners(w.hwnd, false);
}

void WindowManager::relayout(int workspace, int attempt) {
  int gap = 0;
  const QRect area = tilingArea(workspace, &gap);
  if (area.isEmpty()) return;
  bool again = false;
  auto it = mTrees.find(workspace);
  if (it != mTrees.end()) {
    auto places = it->second->layout(area, gap);
    // Omarchy's single_window_aspect_ratio = 1:1: one window alone isn't stretched wide.
    if (mSquareSingle && places.size() == 1 && it->second->bounded() && area.width() > area.height()) {
      QRect square(0, 0, area.height(), area.height());
      square.moveCenter(area.center());
      places = it->second->layout(square, gap);
    }
    for (const auto& [hwnd, rect] : places) {
      auto w = mWindows.find(hwnd);
      if (w == mWindows.end() || w->fullscreen) continue;
      if (!it->second->bounded()) {
        // Scrolling: a column not wholly in view is hidden, never put off screen (it
        // would show on the next monitor) or half under the bar.
        const bool inView = rect.left() >= area.left() - 2 && rect.right() <= area.right() + 2;
        const bool shownWorkspace = workspace == activeOn(monitorOfWorkspace(workspace));
        if (!inView && !w->scrolledOut) {
          setShown(*w, false);
          w->scrolledOut = w->hiddenByUs;
          writeJournal();
          continue;
        }
        if (!inView) continue;
        if (w->scrolledOut) {
          w->scrolledOut = false;
          if (shownWorkspace) setShown(*w, true);
          writeJournal();
        }
      }
      QRect place = rect;
      if (w->group) {
        // The group's bar on top of its tile (Omarchy: 22 px), its windows under it; the
        // hidden ones are put there too, so a switch shows them in place.
        auto g = mGroups.find(w->group);
        if (g != mGroups.end()) {
          const int bar = qRound(22 * scaleOf(monitorOfWorkspace(workspace)));
          g->second.barRect = QRect(rect.left(), rect.top(), rect.width(), bar);
          place = rect.adjusted(0, bar, 0, 0);
          for (HWND member : std::as_const(g->second.members)) {
            if (member == hwnd) continue;
            auto m = mWindows.find(member);
            if (m == mWindows.end()) continue;
            m->tileRect = place;
            placeVisible(member, place);
          }
        }
      }
      if (w->tileRect != place) mEnforced.remove(hwnd);
      w->tileRect = place;
      mPlacedAt.insert(hwnd, QDateTime::currentMSecsSinceEpoch());
      // Its size at once, its place by sliding there.
      again |= !placeVisible(hwnd, place, [this, &w](QPoint at) { return slide(*w, at); });
    }
  }
  // Full screen covers the monitor (the bar steps aside for it); full width covers the
  // area tiles share.
  QRect full;
  monitorRects(monitorOfWorkspace(workspace), &full, nullptr);
  for (auto& w : mWindows) {
    if (w.workspace != workspace || !w.fullscreen) continue;
    again |= !placeVisible(w.hwnd, w.fullscreen == 1 ? full : area);
  }
  if (again && attempt < 3) QTimer::singleShot(150, this, [this, workspace, attempt] { relayout(workspace, attempt + 1); });
  if (!mGroups.empty()) scheduleGroupBars();
}

// ---------------------------------------------------------------- groups

void WindowManager::toggleGroup() {
  const HWND hwnd = target();
  auto it = mWindows.find(hwnd);
  if (it == mWindows.end() || !it->tiled) return;
  if (!it->group) {
    // A group of one: windows join it (Super+Alt+arrow, or opened while it has focus).
    const int id = mNextGroup++;
    Group& g = mGroups[id];
    g.members << hwnd;
    g.shown = hwnd;
    g.bar = std::make_unique<GroupBar>([this, id](int index) {
      auto found = mGroups.find(id);
      if (found != mGroups.end() && index < found->second.members.size()) showInGroup(id, found->second.members[index]);
    });
    it->group = id;
    qInfo("wm: %s starts a group", qPrintable(it->processName));
    relayout(it->workspace);
    return;
  }
  // Grouped: the group comes apart, each window a tile of its own again.
  const int id = it->group;
  auto g = mGroups.find(id);
  if (g == mGroups.end()) return;
  const HWND shown = g->second.shown;
  const QList<HWND> members = g->second.members;
  const int ws = it->workspace;
  int gap = 0;
  const QRect area = tilingArea(ws, &gap);
  for (HWND member : members) {
    auto m = mWindows.find(member);
    if (m == mWindows.end()) continue;
    m->group = 0;
    if (member == shown) continue;
    m->groupHidden = false;
    tiler(ws).insert(member, shown, area, gap);
    if (ws == activeOn(monitorOfWorkspace(ws))) setShown(*m, true);
  }
  mGroups.erase(id);
  qInfo("wm: group of %d windows comes apart", int(members.size()));
  writeJournal();
  relayout(ws);
  activate(shown);
}

// Joins `group`, as the window it shows. The window leaves its own tile (and group).
void WindowManager::joinGroup(Window& w, int group) {
  auto g = mGroups.find(group);
  if (g == mGroups.end() || w.group == group) return;
  if (w.group) leaveGroup(w);
  auto it = mTrees.find(w.workspace);
  if (it != mTrees.end() && it->second->contains(w.hwnd) && w.hwnd != g->second.shown) it->second->remove(w.hwnd);
  w.group = group;
  w.tiled = true;
  const int at = int(g->second.members.indexOf(g->second.shown));
  g->second.members.insert(at + 1, w.hwnd);
  // Shown in the group's tile: hidden first, it comes up in place.
  w.groupHidden = true;
  if (!w.hiddenByUs) setShown(w, false);
  showInGroup(group, w.hwnd);
}

bool WindowManager::leaveGroup(Window& w) {
  auto g = mGroups.find(w.group);
  w.group = 0;
  w.groupHidden = false;
  if (g == mGroups.end()) return true;
  Group& group = g->second;
  const int at = int(group.members.indexOf(w.hwnd));
  group.members.removeAll(w.hwnd);
  if (group.members.isEmpty()) {
    mGroups.erase(g);
    return true; // the group's last: its tile is its own
  }
  if (group.shown != w.hwnd) return false;
  // It was the one shown: the next one takes the tile.
  const HWND next = group.members[qMin(at, int(group.members.size()) - 1)];
  if (auto tree = mTrees.find(w.workspace); tree != mTrees.end()) tree->second->replace(w.hwnd, next);
  group.shown = next;
  if (auto n = mWindows.find(next); n != mWindows.end()) {
    n->groupHidden = false;
    if (n->workspace == activeOn(monitorOfWorkspace(n->workspace))) setShown(*n, true);
  }
  relayout(w.workspace);
  return false;
}

void WindowManager::showInGroup(int group, HWND hwnd) {
  auto g = mGroups.find(group);
  if (g == mGroups.end() || !g->second.members.contains(hwnd)) return;
  const HWND old = g->second.shown;
  auto now = mWindows.find(hwnd);
  if (now == mWindows.end()) return;
  const int ws = now->workspace;
  if (old != hwnd) {
    if (auto tree = mTrees.find(ws); tree != mTrees.end()) tree->second->replace(old, hwnd);
    g->second.shown = hwnd;
    // The new one up (already in place) before the old one goes: no gap shows.
    now->groupHidden = false;
    if (ws == activeOn(monitorOfWorkspace(ws))) setShown(*now, true);
    if (auto o = mWindows.find(old); o != mWindows.end()) {
      o->groupHidden = true;
      setShown(*o, false);
    }
    writeJournal();
  }
  relayout(ws);
  activate(hwnd);
}

void WindowManager::moveIntoGroup(QChar dir) {
  const HWND hwnd = target();
  auto it = mWindows.find(hwnd);
  if (it == mWindows.end() || !it->tiled) return;
  HWND other = tiler(it->workspace).neighbour(hwnd, dir);
  if (!other) other = neighbour(hwnd, dir, true);
  auto o = mWindows.find(other);
  // Only into a group, as Hyprland's moveintogroup.
  if (o == mWindows.end() || !o->group || o->group == it->group) return;
  qInfo("wm: %s joins a group", qPrintable(it->processName));
  joinGroup(*it, o->group);
}

void WindowManager::moveOutOfGroup() {
  const HWND hwnd = target();
  auto it = mWindows.find(hwnd);
  if (it == mWindows.end() || !it->group) return;
  const int group = it->group;
  const HWND beside = mGroups.count(group) ? mGroups[group].shown : nullptr;
  if (leaveGroup(*it)) {
    relayout(it->workspace); // was alone in it: the tile stays its own, the bar goes
    return;
  }
  // A tile of its own again, next to the group.
  int gap = 0;
  const QRect area = tilingArea(it->workspace, &gap);
  const HWND next = mGroups.count(group) ? mGroups[group].shown : beside;
  tiler(it->workspace).insert(hwnd, next, area, gap);
  if (it->hiddenByUs) setShown(*it, true);
  writeJournal();
  relayout(it->workspace);
  activate(hwnd);
}

void WindowManager::groupCycle(int delta) {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || !it->group) return;
  const Group& g = mGroups[it->group];
  const int n = int(g.members.size());
  if (n < 2) return;
  const int at = int(g.members.indexOf(g.shown));
  showInGroup(it->group, g.members[((at + delta) % n + n) % n]);
}

void WindowManager::groupActivate(int index) {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || !it->group) return;
  const Group& g = mGroups[it->group];
  if (index >= 1 && index <= g.members.size()) showInGroup(it->group, g.members[index - 1]);
}

void WindowManager::scheduleGroupBars() {
  if (mGroupBarsPending) return;
  mGroupBarsPending = true;
  QTimer::singleShot(0, this, [this] {
    mGroupBarsPending = false;
    updateGroupBars();
  });
}

void WindowManager::updateGroupBars() {
  for (auto& [id, g] : mGroups) {
    if (!g.bar) continue;
    auto w = mWindows.constFind(g.shown);
    const bool visible = w != mWindows.cend() && w->tiled && !w->hiddenByUs && !w->fullscreen && IsWindowVisible(w->hwnd) &&
                         w->workspace == activeOn(monitorOfWorkspace(w->workspace)) && !g.barRect.isEmpty();
    if (!visible) {
      g.bar->hide();
      continue;
    }
    QStringList titles;
    for (HWND member : std::as_const(g.members)) {
      wchar_t text[256];
      titles << QString::fromWCharArray(text, GetWindowTextW(member, text, 256));
    }
    GroupBar::Look look;
    look.accent = mBorderColor;
    look.background = mThemeBackground;
    look.foreground = mThemeForeground;
    look.fontPx = qRound(12 * 96.0 / 72.0 * scaleOf(monitorOfWorkspace(w->workspace))); // 12 pt
    g.bar->show(g.barRect, titles, int(g.members.indexOf(g.shown)), look);
  }
}

// After the layout made what room it could: a tile still under its window's minimum
// means these windows don't fit on one screen. The one used least recently moves to a
// free workspace (without switching to it), until the rest fit.
void WindowManager::relieve(int workspace, int round) {
  auto tree = mTrees.find(workspace);
  if (workspace < 1 || tree == mTrees.end() || round > 5 || !tree->second->bounded()) return;
  const QList<HWND> tiles = tree->second->windows();
  if (tiles.size() < 2) return;
  bool cramped = false;
  for (HWND hwnd : tiles) {
    const QSize min = mMinSize.value(hwnd);
    const QRect r = mWindows.value(hwnd).tileRect;
    if (min.isValid() && (r.width() < min.width() - 3 || r.height() < min.height() - 3)) cramped = true;
  }
  if (!cramped) return;
  HWND victim = nullptr;
  for (HWND hwnd : tiles) {
    if (!mFocusOrder.contains(hwnd)) victim = hwnd; // never focused: least recent of all
  }
  if (!victim) {
    for (auto i = mFocusOrder.size() - 1; i >= 0 && !victim; i--) {
      if (tiles.contains(mFocusOrder[i])) victim = mFocusOrder[i];
    }
  }
  auto it = mWindows.find(victim);
  if (it == mWindows.end() || victim == mActive) return;
  const int free = freeWorkspace(monitorOfWorkspace(workspace), workspace);
  if (!free) return;
  qInfo("wm: workspace %d can't fit its windows: %s moves to workspace %d", workspace, qPrintable(it->processName), free);
  untile(*it);
  it->workspace = free;
  tile(*it);
  if (free != activeOn(monitorOfWorkspace(free))) setShown(*it, false);
  writeJournal();
  relayout(workspace);
  emit workspacesChanged();
  QTimer::singleShot(400, this, [this, workspace, round] { relieve(workspace, round + 1); });
}

void WindowManager::settle() {
  const QSet<HWND> settling = std::exchange(mSettling, {});
  for (HWND hwnd : settling) {
    auto it = mWindows.find(hwnd);
    if (it != mWindows.end()) enforce(*it);
  }
}

// Omarchy suppresses maximize requests and Hyprland sizes every tile: here a tile that
// changed on its own goes back. Its own minimum size is the one thing it gets to keep.
void WindowManager::enforce(Window& w) {
  if (!w.tiled || w.fullscreen || w.hiddenByUs || w.inMoveSize || mDrag.hwnd == w.hwnd || !IsWindowVisible(w.hwnd) || IsIconic(w.hwnd) ||
      w.tileRect.isEmpty())
    return;
  if (IsZoomed(w.hwnd)) {
    // Maximized itself (an app restoring its last state, a title bar double click):
    // Super+Alt+F is the full-width toggle here, as on Omarchy.
    qInfo("wm: %s maximized itself: back to its tile", qPrintable(w.processName));
    placeVisible(w.hwnd, w.tileRect); // restores it first
    QTimer::singleShot(150, this, [this, ws = w.workspace] { relayout(ws); });
    return;
  }
  // Asked to move just now: it may not have yet. Judge it once it has had the time.
  if (QDateTime::currentMSecsSinceEpoch() - mPlacedAt.value(w.hwnd) < 200) {
    mSettling.insert(w.hwnd);
    mSettleTimer->start();
    return;
  }
  const QRect actual = visibleRect(w.hwnd), target = w.tileRect;
  auto same = [](int a, int b) { return qAbs(a - b) <= 3; };
  if (same(actual.left(), target.left()) && same(actual.top(), target.top()) && same(actual.width(), target.width()) &&
      same(actual.height(), target.height())) {
    mEnforced.remove(w.hwnd);
    return;
  }
  if (same(actual.left(), target.left()) && same(actual.top(), target.top()) &&
      (actual.width() > target.width() + 3 || actual.height() > target.height() + 3)) {
    // In place but bigger: as small as it goes. Learn it; the layout makes room.
    const QSize known = mMinSize.value(w.hwnd, QSize(0, 0));
    QSize min = known;
    if (actual.width() > target.width() + 3) min.setWidth(qMax(known.width(), actual.width()));
    if (actual.height() > target.height() + 3) min.setHeight(qMax(known.height(), actual.height()));
    if (min != known) {
      mMinSize.insert(w.hwnd, min);
      qInfo("wm: %s is at least %dx%d", qPrintable(w.processName), min.width(), min.height());
      relayout(w.workspace);
      relieve(w.workspace);
    }
    return; // known already: the area is too small for it, leave it
  }
  // Moved or resized by the app itself. Put it back, a few times: past that it fights,
  // and fighting would only make it flicker.
  const int n = ++mEnforced[w.hwnd];
  if (n <= 3) {
    placeVisible(w.hwnd, target);
    mPlacedAt.insert(w.hwnd, QDateTime::currentMSecsSinceEpoch());
  }
  else if (n == 4) qInfo("wm: %s keeps moving itself; leaving it", qPrintable(w.processName));
}

void WindowManager::setLayout(int workspace, const QString& mode) {
  if (!isTiled(mode) && mode != QLatin1String("floating")) return;
  if (isTiled(mode) && isTiled(layoutOf(workspace)) && mode != layoutOf(workspace)) {
    // From one tiled layout to the other: the tiles start over in the new one.
    for (auto& w : mWindows) {
      if (w.workspace == workspace) untile(w);
    }
    mTrees.erase(workspace);
  }
  mLayouts.insert(workspace, mode);
  if (workspace > 0) saveLayout(QString::number(workspace), QStringLiteral("o.workspace_mode({ workspace = \"%1\", mode = \"%2\" })").arg(workspace).arg(mode));
  if (mode == QLatin1String("floating")) {
    for (auto& w : mWindows) {
      if (w.workspace == workspace) untile(w); // stay where they are, now free
    }
  } else {
    // Oldest focus first, so the most recent window ends up the newest split.
    for (auto i = mFocusOrder.size() - 1; i >= 0; i--) {
      auto it = mWindows.find(mFocusOrder[i]);
      if (it != mWindows.end() && it->workspace == workspace && !it->hiddenByUs && shouldTile(it->hwnd)) tile(*it);
    }
    for (auto& w : mWindows) {
      if (w.workspace == workspace && !w.hiddenByUs && shouldTile(w.hwnd)) tile(w);
    }
  }
  relayout(workspace);
  qInfo("wm: workspace %d layout %s", workspace, qPrintable(mode));
  // What Hyprland sends after a layout change reloads its config; widgets re-read layouts.
  emit rawEvent(QStringLiteral("configreloaded"), QString());
}

void WindowManager::cycleLayout(bool back) {
  // Omarchy's order: dwindle, floating, scrolling.
  static const QStringList order{QStringLiteral("dwindle"), QStringLiteral("floating"), QStringLiteral("scrolling")};
  const int ws = activeWorkspace();
  const int at = qMax(0, int(order.indexOf(layoutOf(ws))));
  setLayout(ws, order[(at + (back ? 2 : 1)) % 3]);
}

void WindowManager::closeActive() {
  // The window the user is in: a managed one, or any ordinary window of another app.
  HWND hwnd = target();
  if (!hwnd && !mTargeted) {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    const QString cls = fg ? windowClass(fg) : QString();
    if (fg && pid != GetCurrentProcessId() && cls != QLatin1String("Progman") && cls != QLatin1String("WorkerW") &&
        cls != QLatin1String("Shell_TrayWnd"))
      hwnd = fg;
  }
  if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
}

void WindowManager::toggleFloating() {
  const HWND active = target();
  auto it = mWindows.find(active);
  if (it == mWindows.end()) return;
  Window& w = *it;
  w.userFloating = w.tiled;
  w.askedAt = 0;
  if (w.tiled) {
    untile(w);
    // Float where it was before it tiled, or centred at two thirds of the area.
    QRect area = tilingArea(w.workspace, nullptr);
    QRect target(0, 0, area.width() * 2 / 3, area.height() * 2 / 3);
    target.moveCenter(area.center());
    if (w.hasPlacement && !w.savedMaximized) {
      const RECT& n = w.savedRect;
      const QRect normal(QPoint(n.left, n.top), QPoint(n.right - 1, n.bottom - 1));
      if (area.intersects(normal) && normal.width() > 100 && normal.height() > 100) {
        SetWindowPos(w.hwnd, nullptr, n.left, n.top, n.right - n.left, n.bottom - n.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
        relayout(w.workspace);
        return;
      }
    }
    placeVisible(w.hwnd, target);
  } else {
    tile(w);
  }
  relayout(w.workspace);
}

void WindowManager::togglePin() {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || (it->tiled && !it->pinned)) return; // Hyprland pins floating windows only
  it->pinned = !it->pinned;
  emit windowsChanged();
}

void WindowManager::toggleTransparency() {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || it->unmanageable) return;
  it->opacityToggle = it->opacityToggle ? 0 : it->alpha < 240 ? -1 : 1;
  applyOpacity(*it);
}

// How see-through it is: Appearance > Window Opacity over the rules, and Super+Backspace
// over both. Full screen and games are always solid.
void WindowManager::applyOpacity(Window& w) {
  if (w.unmanageable || !IsWindow(w.hwnd)) return;
  const bool focused = w.hwnd == mActive;
  double share = focused ? w.rule.opacity : w.rule.opacityInactive;
  if (mOpacity == QLatin1String("opaque")) share = 1;
  else if (mOpacity == QLatin1String("glassy")) share = 0.75;
  if (w.opacityToggle) share = w.opacityToggle > 0 ? 0.9 : 1;
  if (w.fullscreen == 1 || w.game) share = 1;
  const int alpha = qRound(share * 255);
  if (alpha == w.alpha || !setSeeThrough(w.hwnd, alpha, w.transparent)) return;
  w.alpha = alpha;
  const bool was = std::exchange(w.transparent, alpha < 255);
  if (was != w.transparent) writeJournal();
}

void WindowManager::tagWindow(const QString& tag) {
  auto it = mWindows.find(target());
  const bool add = tag.startsWith(QLatin1Char('+')), remove = tag.startsWith(QLatin1Char('-'));
  const QString name = add || remove ? tag.mid(1) : tag;
  if (it == mWindows.end() || name.isEmpty()) return;
  const bool has = it->tags.contains(name);
  if (has && !add) it->tags.removeAll(name);
  else if (!has && !remove) it->tags << name;
  emit windowsChanged();
}

// Floating windows, by their visible bounds. A window gets to a size on its own time, so
// what follows a resize goes by the size asked for.
void WindowManager::resizeWindowTo(int width, int height) {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || it->tiled || it->fullscreen) return;
  const QRect area = tilingArea(it->workspace, nullptr);
  const qreal scale = scaleOf(monitorOfWorkspace(it->workspace));
  it->askedSize = QSize(qRound(width * scale), qRound(height * scale)).boundedTo(area.size());
  it->askedAt = QDateTime::currentMSecsSinceEpoch();
  placeVisible(it->hwnd, QRect(visibleRect(it->hwnd).topLeft(), it->askedSize));
}

void WindowManager::centerWindow() {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || it->tiled || it->fullscreen) return;
  QRect r = visibleRect(it->hwnd);
  if (QDateTime::currentMSecsSinceEpoch() - it->askedAt < 1000) r.setSize(it->askedSize);
  r.moveCenter(tilingArea(it->workspace, nullptr).center());
  placeVisible(it->hwnd, r);
}

void WindowManager::moveWindowTo(int x, int y) {
  auto it = mWindows.find(target());
  if (it == mWindows.end() || it->tiled || it->fullscreen) return;
  const int mon = monitorOfWorkspace(it->workspace);
  QRect full;
  if (!monitorRects(mon, &full, nullptr)) return;
  QRect r = visibleRect(it->hwnd);
  if (QDateTime::currentMSecsSinceEpoch() - it->askedAt < 1000) r.setSize(it->askedSize);
  // Hyprland's coordinates: from the first monitor's corner, scaled within each one.
  r.moveTo(full.left() + qRound((x - full.left()) * scaleOf(mon)), full.top() + qRound((y - full.top()) * scaleOf(mon)));
  placeVisible(it->hwnd, r);
}

void WindowManager::readToggles() {
  const QString dir = stateFolder() + QStringLiteral("toggles/hypr/");
  mNoGaps = QFileInfo::exists(dir + QStringLiteral("window-no-gaps.lua"));
  mSquareSingle = QFileInfo::exists(dir + QStringLiteral("single-window-aspect-ratio.lua"));
  mNoAnimations = QFileInfo::exists(dir + QStringLiteral("no-animations.lua"));
  mOpacity = QFileInfo::exists(dir + QStringLiteral("window-opaque.lua")) ? QStringLiteral("opaque")
             : QFileInfo::exists(dir + QStringLiteral("window-glassy.lua")) ? QStringLiteral("glassy") : QString();
  bool rounded = QFileInfo::exists(dir + QStringLiteral("corners-rounded.lua"));
  if (!rounded && !QFileInfo::exists(dir + QStringLiteral("corners-sharp.lua"))) {
    // As the theme has them. Windows draws one radius.
    QFile theme(stateFolder() + QStringLiteral("current/theme/hyprland.lua"));
    static const QRegularExpression rounding(QStringLiteral(R"re((?<![\w.])rounding\s*=\s*(\d+))re"));
    if (theme.open(QIODevice::ReadOnly)) rounded = rounding.match(QString::fromUtf8(theme.readAll())).captured(1).toInt() > 0;
  }
  const bool changed = std::exchange(mRounded, rounded) != rounded;
  for (auto& w : mWindows) {
    if (changed && w.tiled) setSquareCorners(w.hwnd, true);
    applyOpacity(w);
  }
}

// Omarchy's workspace-layouts folder: default.lua, and <workspace>.lua for one of its own.
void WindowManager::readLayouts() {
  static const QRegularExpression mode(QStringLiteral(R"re((?:mode|default)\s*=\s*"(dwindle|floating|scrolling)")re"));
  for (const QFileInfo& f : QDir(stateFolder() + QStringLiteral("workspace-layouts")).entryInfoList({QStringLiteral("*.lua")}, QDir::Files)) {
    QFile file(f.filePath());
    if (!file.open(QIODevice::ReadOnly)) continue;
    const QString value = mode.match(QString::fromUtf8(file.readAll())).captured(1);
    if (value.isEmpty()) continue;
    if (f.completeBaseName() == QLatin1String("default")) mDefaultLayout = value;
    else if (const int workspace = f.completeBaseName().toInt(); workspace > 0) mLayouts.insert(workspace, value);
  }
}

void WindowManager::setDefaultLayout(const QString& mode) {
  if (!isTiled(mode) && mode != QLatin1String("floating")) return;
  QSet<int> busy;
  for (const auto& w : std::as_const(mWindows))
    if (w.workspace > 0) busy << w.workspace;
  for (const int workspace : std::as_const(busy))
    if (!mLayouts.contains(workspace) && layoutOf(workspace) != mode) {
      mLayouts.insert(workspace, layoutOf(workspace));
      saveLayout(QString::number(workspace), QStringLiteral("o.workspace_mode({ workspace = \"%1\", mode = \"%2\" })").arg(workspace).arg(layoutOf(workspace)));
    }
  for (const int workspace : mLayouts.keys())
    if (workspace > 0 && !busy.contains(workspace)) {
      mLayouts.remove(workspace);
      QFile::remove(stateFolder() + QStringLiteral("workspace-layouts/%1.lua").arg(workspace));
    }
  for (auto tree = mTrees.begin(); tree != mTrees.end();) {
    if (tree->first > 0 && !busy.contains(tree->first)) tree = mTrees.erase(tree); // made anew, in the new layout
    else ++tree;
  }
  mDefaultLayout = mode;
  saveLayout(QStringLiteral("default"), QStringLiteral("o.workspace_mode({ default = \"%1\" })").arg(mode));
  qInfo("wm: default layout %s", qPrintable(mode));
  emit rawEvent(QStringLiteral("configreloaded"), QString());
}

void WindowManager::reloadConfig() {
  if (qEnvironmentVariableIsSet("WINAKASE_TEST_MONITORS")) rebuildMonitors();
  readToggles();
  reloadTheme();
  relayoutShown();
  refreshBorder();
  emit rawEvent(QStringLiteral("configreloaded"), QString());
}

void WindowManager::toggleFullscreen(int mode) {
  const HWND active = target();
  auto it = mWindows.find(active);
  if (it == mWindows.end()) return;
  Window& w = *it;
  if (w.fullscreen == mode) {
    w.fullscreen = 0;
    if (!w.tiled) {
      const RECT& r = w.beforeFullscreen;
      SetWindowPos(w.hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
  } else {
    if (!w.fullscreen && !w.tiled) GetWindowRect(w.hwnd, &w.beforeFullscreen);
    savePlacement(w);
    w.fullscreen = mode;
    BringWindowToTop(w.hwnd);
  }
  relayout(w.workspace);
  updateFullscreenBar();
  writeJournal();
}

// Hyprland hides the bar under a full-screen window: while a shown workspace has one.
void WindowManager::updateFullscreenBar() {
  bool any = false;
  for (const auto& w : std::as_const(mWindows)) {
    if (w.fullscreen == 1 && !w.hiddenByUs && w.workspace == activeOn(monitorOfWorkspace(w.workspace))) any = true;
  }
  qs::AppBar::setWmFullscreen(any);
  updateInhibit();
}

void WindowManager::toggleSplit() {
  const HWND active = target();
  auto it = mWindows.find(active);
  if (it == mWindows.end() || !it->tiled) return;
  tiler(it->workspace).toggleSplit(active);
  relayout(it->workspace);
}

HWND WindowManager::neighbour(HWND from, QChar dir, bool tiledOnly) const {
  auto src = mWindows.constFind(from);
  if (src == mWindows.cend()) return nullptr;
  const QRect a = visibleRect(from);
  HWND best = nullptr;
  double bestScore = 0;
  for (const auto& w : mWindows) {
    if (w.hwnd == from || w.workspace != src->workspace || w.hiddenByUs || IsIconic(w.hwnd)) continue;
    if (tiledOnly && !w.tiled) continue;
    const QRect c = visibleRect(w.hwnd);
    int distance = 0, overlap = 0;
    // Distance along the direction; overlap across it. Neighbours that share an edge
    // span come first, the nearest of them wins.
    switch (dir.unicode()) {
    case 'l': distance = a.left() - c.right(); overlap = qMin(a.bottom(), c.bottom()) - qMax(a.top(), c.top()); break;
    case 'r': distance = c.left() - a.right(); overlap = qMin(a.bottom(), c.bottom()) - qMax(a.top(), c.top()); break;
    case 'u': distance = a.top() - c.bottom(); overlap = qMin(a.right(), c.right()) - qMax(a.left(), c.left()); break;
    case 'd': distance = c.top() - a.bottom(); overlap = qMin(a.right(), c.right()) - qMax(a.left(), c.left()); break;
    default: return nullptr;
    }
    if (distance < -a.width() / 4 && (dir == QLatin1Char('l') || dir == QLatin1Char('r'))) continue;
    if (distance < -a.height() / 4 && (dir == QLatin1Char('u') || dir == QLatin1Char('d'))) continue;
    const QPoint d = c.center() - a.center();
    const double score = qMax(0, distance) + (overlap > 0 ? 0.0 : 100000.0 + qAbs(dir == QLatin1Char('l') || dir == QLatin1Char('r') ? d.y() : d.x()));
    if (!best || score < bestScore) {
      best = w.hwnd;
      bestScore = score;
    }
  }
  return best;
}

void WindowManager::focusDirection(QChar dir) {
  const HWND from = target();
  auto it = mWindows.find(from);
  // The layout's own order first (scrolling: into columns out of view).
  if (it != mWindows.end() && it->tiled) {
    if (HWND next = tiler(it->workspace).neighbour(from, dir)) {
      focusTile(next);
      return;
    }
  }
  if (HWND next = neighbour(from, dir, false)) activate(next);
}

// A tile scrolled out of view comes in before it is activated.
void WindowManager::focusTile(HWND hwnd) {
  auto it = mWindows.find(hwnd);
  if (it == mWindows.end()) return;
  int gap = 0;
  const QRect area = tilingArea(it->workspace, &gap);
  if (tiler(it->workspace).reveal(hwnd, area, gap)) relayout(it->workspace);
  activate(hwnd);
}

void WindowManager::swapDirection(QChar dir) {
  const HWND active = target();
  auto it = mWindows.find(active);
  if (it == mWindows.end() || !it->tiled) return;
  HWND other = tiler(it->workspace).neighbour(active, dir);
  if (!other) other = neighbour(active, dir, true);
  if (!other) return;
  tiler(it->workspace).swap(active, other);
  relayout(it->workspace);
}

void WindowManager::resizeActive(int dx, int dy) {
  const HWND active = target();
  auto it = mWindows.find(active);
  if (it == mWindows.end()) return;
  Window& w = *it;
  const qreal scale = scaleOf(monitorOfWorkspace(w.workspace));
  const int px = qRound(dx * scale), py = qRound(dy * scale);
  if (w.tiled) {
    int gap = 0;
    const QRect area = tilingArea(w.workspace, &gap);
    tiler(w.workspace).resize(w.hwnd, px, py, area, gap);
    relayout(w.workspace);
  } else {
    RECT r{};
    GetWindowRect(w.hwnd, &r);
    SetWindowPos(w.hwnd, nullptr, 0, 0, qMax(100, int(r.right - r.left) + px), qMax(60, int(r.bottom - r.top) + py),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
  }
}

void WindowManager::tileNewWindow(HWND hwnd) {
  auto it = mWindows.find(hwnd);
  if (it == mWindows.end()) return;
  const bool placing = it->placing;
  // Many have their title only by now.
  if (const QString title = windowText(hwnd); title != it->title && !it->tiled) {
    it->title = title;
    applyRules(*it);
  }
  if (it->tiled || (it->hiddenByUs && !placing) || !IsWindowVisible(hwnd)) {
    if (placing) showPlaced(hwnd);
    return;
  }
  if (!it->rule.workspace.isEmpty()) {
    // Where a rule sends it: along with the user, or not ("silent").
    const QString name = it->rule.workspace;
    const bool special = name.startsWith(QLatin1String("special")), follow = !it->rule.silent;
    withTarget(hwnd, [&] {
      if (special) moveActiveToSpecial(name.contains(QLatin1Char(':')) ? name.section(QLatin1Char(':'), 1) : name, follow);
      else if (name.toInt() > 0 && name.toInt() != it->workspace) moveActiveToWorkspace(name.toInt(), follow);
    });
    it = mWindows.find(hwnd);
    if (it == mWindows.end()) return;
  }
  if (!isTiled(layoutOf(it->workspace)) || !shouldTile(hwnd)) {
    if (!it->game) {
      placeByRule(*it);
      if (it->rule.move.isEmpty() && !it->rule.center && it->rule.size.isEmpty()) qs::AppBar::fitToWorkArea(reinterpret_cast<quintptr>(hwnd));
    }
    if (placing) showPlaced(hwnd);
    return;
  }
  if (it->tiled) { // by the rule's move
    relayout(it->workspace);
    if (placing) showPlaced(hwnd);
    return;
  }
  // Opened while a group has the focus: it joins the group (Hyprland's auto_group).
  if (auto a = mWindows.find(mActive); a != mWindows.end() && a->hwnd != hwnd && a->group && a->workspace == it->workspace) {
    const int group = a->group;
    tile(*it);
    joinGroup(*it, group);
    if (placing) showPlaced(hwnd);
    return;
  }
  // How small it goes, asked before it is placed: the layout makes room for it once,
  // rather than learning it from the window refusing its tile.
  measureMinSize(*it);
  if (it->workspace > 0 && tooCrowded(it->workspace, hwnd)) {
    // No room for another tile here: the window opens on the next free workspace.
    const int mon = monitorOfWorkspace(it->workspace);
    if (const int free = freeWorkspace(mon, it->workspace)) {
      qInfo("wm: %s opens on workspace %d (no room on %d)", qPrintable(it->processName), free, it->workspace);
      it->workspace = free;
      it->placing = false;
      tile(*it);
      focusWorkspace(free); // shows it, laid out
      activate(hwnd);
      emit workspacesChanged();
      return;
    }
  }
  tile(*it);
  relayout(it->workspace);
  if (placing) showPlaced(hwnd);
}

// A window that appeared while the shell runs: managed, kept out of sight, then tiled
// (or fitted) once it has settled.
void WindowManager::newWindow(HWND hwnd) {
  manage(hwnd);
  // As in Hyprland, on the special workspace open over the monitor in use: beneath, it
  // would open in the dark. The console's agent takes a while to start: it goes there
  // even when the console was closed meanwhile.
  if (auto n = mWindows.find(hwnd); n != mWindows.end() && !IsIconic(hwnd)) {
    const bool terminal = n->className == QLatin1String("CASCADIA_HOSTING_WINDOW_CLASS") || n->className == QLatin1String("ConsoleWindowClass");
    if (terminal && !mConsoleSeed.hasExpired()) {
      n->workspace = specialId(QStringLiteral("qconsole"));
      mConsoleSeed = QDeadlineTimer(0);
    } else if (mSpecialShown && mSpecialMonitor == mFocusedMonitor) {
      n->workspace = mSpecialShown;
    }
  }
  // One to be tiled stays out of sight until it is in its tile: no jump from where it
  // opened, and its size can be measured unseen.
  const auto moved = [this](const Window& w) { return !w.game && !(w.rule.workspace.isEmpty() && w.rule.size.isEmpty() && w.rule.move.isEmpty() && !w.rule.center); };
  if (auto n = mWindows.find(hwnd); n != mWindows.end() && ((isTiled(layoutOf(n->workspace)) && shouldTile(hwnd)) || moved(*n)) &&
                                    !IsIconic(hwnd) && setCloaked(hwnd, true)) {
    n->placing = n->cloakedByUs = n->hiddenByUs = true;
    writeJournal();
    // Never left hidden: whatever happens to the layout, it shows within a second.
    QTimer::singleShot(1000, this, [this, hwnd] { showPlaced(hwnd); });
  }
  // New windows often place themselves right after showing: tile (or fit) them once
  // they settle.
  QTimer::singleShot(250, this, [this, hwnd] {
    tileNewWindow(hwnd);
    // For a special workspace closed meanwhile, and too new to be cloaked before: now.
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end() || it->workspace > 0 || it->workspace == mSpecialShown || it->hiddenByUs) return;
    setShown(*it, false);
    writeJournal();
    if (GetForegroundWindow() == hwnd) focusWorkspace(activeWorkspace());
  });
  // Hyprland focuses a new window. Windows doesn't when the app was started through
  // Explorer (the launcher, the dock): it opened behind the window that had the focus.
  // After it is placed and shown, so on the workspace it ended up on.
  QTimer::singleShot(600, this, [this, hwnd] {
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end() || it->hiddenByUs || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return;
    if (it->workspace != activeOn(monitorOfWorkspace(it->workspace)) && it->workspace != mSpecialShown) return;
    if (GetForegroundWindow() != hwnd) activate(hwnd);
    if (it->fullscreen || it->game || (!it->rule.fullscreen && !it->rule.maximize)) return;
    withTarget(hwnd, [this, mode = it->rule.fullscreen ? 1 : 2] { toggleFullscreen(mode); });
  });
  emit windowsChanged();
  emit workspacesChanged();
}

// A new window comes out of hiding once the layout's moves have landed.
void WindowManager::showPlaced(HWND hwnd) {
  QTimer::singleShot(120, this, [this, hwnd] {
    auto it = mWindows.find(hwnd);
    if (it == mWindows.end() || !it->placing) return;
    it->placing = false;
    if (it->workspace == activeOn(monitorOfWorkspace(it->workspace)) || it->workspace == mSpecialShown) {
      setShown(*it, true);
      if (it->workspace < 0) SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); // over the dim
    }
    writeJournal();
  });
}

// Its minimum size, found the way Windows enforces it: asked for 1x1, the window shrinks
// only as far as it allows (its WM_GETMINMAXINFO answer, which other processes can't
// read). Only while it is out of sight: the caller has it cloaked or about to be laid
// out anyway. A hung app is skipped, as is one minimized or maximized.
void WindowManager::measureMinSize(Window& w) {
  if (IsIconic(w.hwnd) || IsZoomed(w.hwnd) || IsHungAppWindow(w.hwnd)) return;
  // Not terminals: squeezed, a console scrolls its text up out of view and leaves only
  // the prompt line showing, which looks like an empty window. Their tile is what
  // tells their minimum.
  static const QStringList terminals{QStringLiteral("ConsoleWindowClass"), QStringLiteral("CASCADIA_HOSTING_WINDOW_CLASS"),
                                     QStringLiteral("mintty"), QStringLiteral("VirtualConsoleClass")};
  if (terminals.contains(windowClass(w.hwnd))) return;
  SetWindowPos(w.hwnd, nullptr, 0, 0, 1, 1, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  const QRect after = visibleRect(w.hwnd);
  const QSize min(after.width(), after.height());
  if (min.width() <= 1 || min.height() <= 1) return;
  const QSize known = mMinSize.value(w.hwnd);
  const QSize merged(qMax(known.width(), min.width()), qMax(known.height(), min.height()));
  mMinSize.insert(w.hwnd, merged);
  qInfo("wm: %s measures at least %dx%d", qPrintable(w.processName), merged.width(), merged.height());
}

// Would one more tile be too small? Dwindle splits the focused tile along its longer
// side; a half under 500 x 350 (logical) is less than most apps can shrink to.
bool WindowManager::tooCrowded(int workspace, HWND incoming) const {
  auto tree = mTrees.find(workspace);
  if (tree == mTrees.end() || tree->second->isEmpty() || !tree->second->bounded()) return false;
  HWND target = lastFocusedTiled(workspace, nullptr);
  const QList<HWND> tiles = tree->second->windows();
  if (!target || !tiles.contains(target)) target = tiles.last();
  const QRect r = mWindows.value(target).tileRect;
  if (r.isEmpty()) return false;
  int gap = 0;
  tilingArea(workspace, &gap);
  const qreal scale = scaleOf(monitorOfWorkspace(workspace));
  const QSize half = r.width() > r.height() ? QSize((r.width() - gap) / 2, r.height()) : QSize(r.width(), (r.height() - gap) / 2);
  // Both halves must take what they hold: the window there now and the one coming.
  const QSize min = mMinSize.value(target), coming = incoming ? mMinSize.value(incoming) : QSize();
  const int needW = qMax(qRound(500 * scale), qMax(min.width(), coming.width()));
  const int needH = qMax(qRound(350 * scale), qMax(min.height(), coming.height()));
  return half.width() < needW || half.height() < needH;
}

int WindowManager::freeWorkspace(int monitor, int after) const {
  if (monitor < 0 || monitor >= mMonitors.size()) return 0;
  const int first = mMonitors[monitor].block * kSlots + 1;
  for (int i = 1; i <= kSlots; i++) {
    const int id = first + (after - first + i) % kSlots;
    bool used = id == mMonitors[monitor].activeWorkspace;
    for (const auto& w : mWindows) used |= w.workspace == id;
    if (!used) return id;
  }
  return 0;
}

// Hyprland's follow_mouse = 1: entering a window focuses it.
void WindowManager::focusUnderPointer(POINT at) {
  if (mDrag.hwnd || mSwitching) return;
  for (int button : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON}) {
    if (GetAsyncKeyState(button) & 0x8000) return; // a selection or drag in progress
  }
  HWND hwnd = GetAncestor(WindowFromPoint(at), GA_ROOT);
  if (!mPointerIn.contains(at.x, at.y)) followPointerTo(at, mWindows.contains(hwnd));
  if (hwnd == mHoverWindow) return;
  mHoverWindow = hwnd;
  // Why a window under the pointer isn't focused: not logged, it comes with every move.
  auto skip = [](const char*) {};
  auto it = mWindows.constFind(hwnd);
  if (it == mWindows.cend()) return skip("not managed");
  if (it->hiddenByUs || IsIconic(hwnd)) return skip("hidden");
  // A special workspace lies over the windows beneath it, dimmed: they are not in play.
  if (mSpecialShown && it->workspace != mSpecialShown) return skip("under the special workspace");
  if (it->rule.noFollowMouse) return skip("no_follow_mouse app");
  HWND fg = GetForegroundWindow();
  if (fg == hwnd || GetAncestor(fg, GA_ROOTOWNER) == hwnd) return;
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  if (pid == GetCurrentProcessId()) return skip("a shell window has the focus"); // our launcher, menu or panel keeps it
  // A menu or popup of the focused app stays open while the pointer crosses others.
  if (fg && !mWindows.contains(fg) && GetWindow(fg, GW_OWNER)) return skip("a popup has the focus");
  activate(hwnd);
  if (GetForegroundWindow() != hwnd) qInfo("wm: follow mouse: %s refused the focus", qPrintable(it->processName));
}

// The pointer came to another monitor: that is the one the keys, the menu and new windows are
// for now, also when there is no window under the pointer that would take the focus.
void WindowManager::followPointerTo(POINT at, bool overWindow) {
  HWND fg = GetForegroundWindow();
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  if (pid == GetCurrentProcessId()) return; // our menu keeps the focus; looked at again after
  if (fg && !mWindows.contains(fg) && GetWindow(fg, GW_OWNER)) return; // so does an app's popup
  for (const auto& l : liveMonitors()) {
    if (!l.full.contains(at.x, at.y)) continue;
    const int i = monitorIndexByName(l.name);
    if (i < 0) return;
    mPointerIn = l.full;
    if (i == mFocusedMonitor) return;
    qInfo("wm: the pointer is on %s", qPrintable(l.name));
    if (overWindow) { // which takes the focus itself
      mFocusedMonitor = i;
      emit monitorsChanged();
    } else {
      focusWorkspace(mMonitors[i].activeWorkspace);
    }
    return;
  }
}

// The user dragged or resized a tiled window by hand: a drag dropped onto another tile
// swaps the two, a resize moves the split; then the layout puts everything in place.
void WindowManager::afterUserMoveSize(Window& w) {
  const QRect now = visibleRect(w.hwnd);
  const QRect was = w.tileRect;
  const int dw = now.width() - was.width(), dh = now.height() - was.height();
  if (qAbs(dw) > 4 || qAbs(dh) > 4) {
    int gap = 0;
    const QRect area = tilingArea(w.workspace, &gap);
    tiler(w.workspace).resize(w.hwnd, dw, dh, area, gap);
  } else {
    POINT cursor{};
    GetCursorPos(&cursor);
    for (const auto& other : mWindows) {
      if (other.hwnd != w.hwnd && other.tiled && other.workspace == w.workspace && other.tileRect.contains(cursor.x, cursor.y)) {
        tiler(w.workspace).swap(w.hwnd, other.hwnd);
        break;
      }
    }
  }
  relayout(w.workspace);
}

// ---------------------------------------------------------------- frames

void WindowManager::setSquareCorners(HWND hwnd, bool square) {
  const int corner = square ? (mRounded ? kCornerRound : kCornerSquare) : kCornerDefault;
  DwmSetWindowAttribute(hwnd, kDwmCornerPreference, &corner, sizeof(corner));
}

void WindowManager::reloadTheme() {
  // The theme Omarchy's theme-set puts in place; it replaces the whole folder on a switch.
  QString home = qEnvironmentVariable("HOME");
  if (home.size() > 2 && home[0] == QLatin1Char('/') && home[2] == QLatin1Char(':')) home.remove(0, 1); // "/C:/..." (posix style)
  const QString dir = home + QStringLiteral("/.local/state/omarchy/current/theme");
  const QString file = dir + QStringLiteral("/colors.toml");
  static QFileSystemWatcher* watcher = nullptr;
  if (!watcher) {
    watcher = new QFileSystemWatcher(this);
    connect(watcher, &QFileSystemWatcher::fileChanged, this, [this] { QTimer::singleShot(300, this, &WindowManager::reloadTheme); });
    connect(watcher, &QFileSystemWatcher::directoryChanged, this, [this] { QTimer::singleShot(300, this, &WindowManager::reloadTheme); });
  }
  for (const QString& path : {dir, file}) {
    if (QFileInfo::exists(path) && !watcher->files().contains(path) && !watcher->directories().contains(path)) watcher->addPath(path);
  }

  QFile f(file);
  QString text;
  if (f.open(QIODevice::ReadOnly | QIODevice::Text)) text = QString::fromUtf8(f.readAll());
  // Without borders of its own a theme has its accent and grey, as Omarchy's template does.
  const auto value = [&text](const char* key) {
    const QRegularExpression re(QStringLiteral(R"re(^\s*%1\s*=\s*"([^"]*)")re").arg(QLatin1String(key)), QRegularExpression::MultilineOption);
    return re.match(text).captured(1);
  };
  mActiveBorder = Gradient::parse(value("hyprland_active_border"));
  if (mActiveBorder.colors.isEmpty()) {
    const QColor accent(value("accent"));
    mActiveBorder = accent.isValid() ? Gradient{{accent}, 0} : Gradient::parse(QStringLiteral("rgba(33ccffee) rgba(00ff99ee) 45deg"));
  }
  mInactiveBorder = Gradient::parse(value("hyprland_inactive_border"));
  if (mInactiveBorder.colors.isEmpty()) mInactiveBorder = Gradient::parse(QStringLiteral("rgba(595959aa)"));
  for (auto& [hwnd, frame] : mFrames) frame.border.paint(mActiveBorder, mInactiveBorder, frame.active ? 1 : 0);
  // The group bar's colours.
  auto themeColor = [&text](const char* key, COLORREF fallback) {
    const QRegularExpression re(QStringLiteral(R"re(^\s*%1\s*=\s*"#([0-9a-fA-F]{6})")re").arg(QLatin1String(key)), QRegularExpression::MultilineOption);
    const QString h = re.match(text).captured(1);
    if (h.isEmpty()) return fallback;
    const uint v = h.toUInt(nullptr, 16);
    return RGB((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
  };
  mThemeBackground = themeColor("background", mThemeBackground);
  mThemeForeground = themeColor("foreground", mThemeForeground);
  if (!mGroups.empty()) scheduleGroupBars();
  const QColor first = mActiveBorder.colors[0];
  mBorderColor = RGB(first.red(), first.green(), first.blue());
}

// ---------------------------------------------------------------- Super + mouse

bool WindowManager::beginMouseDrag(bool resize, POINT at) {
  HWND hwnd = GetAncestor(WindowFromPoint(at), GA_ROOT);
  if (!hwnd) return false;
  if (!mWindows.contains(hwnd)) {
    HWND owner = GetAncestor(hwnd, GA_ROOTOWNER);
    if (owner && mWindows.contains(owner)) hwnd = owner;
    else if (isManageable(hwnd)) manage(hwnd);
    else return false; // the desktop, the bar, a menu: the click is theirs
  }
  const Window& w = mWindows[hwnd];
  if (w.fullscreen || IsZoomed(hwnd)) return false;
  mDrag = {};
  mDrag.hwnd = hwnd;
  mDrag.resize = resize;
  mDrag.start = mDrag.last = at;
  GetWindowRect(hwnd, &mDrag.startRect);
  mDrag.wasTiled = w.tiled;
  // Resize moves the edges nearest the cursor, as Hyprland does.
  mDrag.right = at.x >= (mDrag.startRect.left + mDrag.startRect.right) / 2;
  mDrag.bottom = at.y >= (mDrag.startRect.top + mDrag.startRect.bottom) / 2;
  QMetaObject::invokeMethod(this, [this, hwnd] { activate(hwnd); }, Qt::QueuedConnection);
  return true;
}

void WindowManager::mouseDragMove(POINT at) {
  auto it = mWindows.find(mDrag.hwnd);
  if (it == mWindows.end() || !IsWindow(mDrag.hwnd)) {
    mDrag = {};
    return;
  }
  const RECT& r0 = mDrag.startRect;
  const int dx = at.x - mDrag.start.x, dy = at.y - mDrag.start.y;
  const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
  if (!mDrag.resize) {
    // A tile follows the cursor too; where it is dropped decides its place.
    SetWindowPos(mDrag.hwnd, nullptr, r0.left + dx, r0.top + dy, 0, 0, flags | SWP_NOSIZE);
  } else if (it->tiled) {
    int gap = 0;
    const QRect area = tilingArea(it->workspace, &gap);
    tiler(it->workspace).moveEdges(mDrag.hwnd, at.x - mDrag.last.x, at.y - mDrag.last.y, mDrag.right, mDrag.bottom, area, gap);
    relayout(it->workspace);
  } else {
    RECT r = r0;
    (mDrag.right ? r.right : r.left) += dx;
    (mDrag.bottom ? r.bottom : r.top) += dy;
    const int minW = 100, minH = 60;
    if (r.right - r.left < minW) (mDrag.right ? r.right = r.left + minW : r.left = r.right - minW);
    if (r.bottom - r.top < minH) (mDrag.bottom ? r.bottom = r.top + minH : r.top = r.bottom - minH);
    SetWindowPos(mDrag.hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, flags);
  }
  mDrag.last = at;
}

void WindowManager::mouseDragEnd(POINT at) {
  mouseDragMove(at);
  const Drag drag = mDrag;
  mDrag = {};
  if (drag.resize || !drag.hwnd) return;
  // Let the last asynchronous move land before asking which monitor the window is on.
  QTimer::singleShot(60, this, [this, drag, at] {
    auto it = mWindows.find(drag.hwnd);
    if (it == mWindows.end()) return;
    const int mon = monitorIndexOf(drag.hwnd);
    const int from = it->workspace;
    if (monitorOfWorkspace(from) != mon) {
      // Dropped on another monitor: it joins what that monitor shows.
      untile(*it);
      it->workspace = activeOn(mon);
      if (drag.wasTiled) tile(*it);
      if (drag.wasTiled) relayout(from);
      relayout(it->workspace);
      writeJournal();
      emit workspacesChanged();
      emit windowsChanged();
      return;
    }
    if (!it->tiled) return;
    for (const auto& other : std::as_const(mWindows)) {
      if (other.hwnd != drag.hwnd && other.tiled && other.workspace == from && other.tileRect.contains(at.x, at.y)) {
        tiler(from).swap(drag.hwnd, other.hwnd);
        break;
      }
    }
    relayout(from); // dropped nowhere in particular: back to its tile
  });
}

// ---------------------------------------------------------------- taskbar

void WindowManager::hideTaskbar() {
  APPBARDATA abd{};
  abd.cbSize = sizeof(abd);
  abd.hWnd = qs::explorerTray();
  if (!abd.hWnd) return;
  mTaskbarState = UINT(SHAppBarMessage(ABM_GETSTATE, &abd));
  mTaskbarHidden = true;
  writeJournal(); // first, so any exit can bring it back
  // Auto-hide gives its edge back to the work area; hiding it keeps it from sliding in.
  abd.lParam = LPARAM(mTaskbarState | ABS_AUTOHIDE);
  SHAppBarMessage(ABM_SETSTATE, &abd);
  ShowWindow(abd.hWnd, SW_HIDE);
  for (HWND w = FindWindowExW(nullptr, nullptr, L"Shell_SecondaryTrayWnd", nullptr); w; w = FindWindowExW(nullptr, w, L"Shell_SecondaryTrayWnd", nullptr))
    ShowWindow(w, SW_HIDE);
  qInfo("wm: taskbar hidden (was state %u)", mTaskbarState);
}

void WindowManager::rehideTaskbar(HWND hwnd) {
  wchar_t cls[64];
  if (!GetClassNameW(hwnd, cls, 64)) return;
  if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0) return;
  // Explorer shows it again now and then (Start, a restart of Explorer): hide it again.
  QTimer::singleShot(0, this, [this, hwnd] {
    if (mTaskbarHidden && IsWindow(hwnd)) ShowWindow(hwnd, SW_HIDE);
  });
}

} // namespace winakase::wm
