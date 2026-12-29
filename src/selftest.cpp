#include "selftest.h"

#include "qs/arrange.h"
#include "wm/monitors.h"

#include "qs/hyprland.h"
#include "wm/wm.h"

#include <QGuiApplication>
#include <QTimer>

#include <dwmapi.h>

#include <functional>
#include <memory>

namespace winakase {
namespace {

struct Step {
  QString dispatch;
  std::function<bool()> check;
  QString expect;
};

bool testVisible() {
  for (const auto& w : wm::WindowManager::instance()->windows()) return IsWindowVisible(w.hwnd);
  return false;
}

int focusedWorkspace() {
  auto* ws = qs::Hyprland::instance()->focusedWorkspace();
  return ws ? ws->property("id").toInt() : 0;
}

int testWorkspace() {
  for (const auto& w : wm::WindowManager::instance()->windows()) return w.workspace;
  return 0;
}

QRect visibleOf(HWND hwnd) {
  RECT r{};
  DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r));
  return QRect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1));
}

QList<wm::Window> tiledWindows() {
  QList<wm::Window> out;
  for (const auto& w : wm::WindowManager::instance()->windows()) {
    if (w.tiled) out << w;
  }
  return out;
}

// The tiles fill the area: inside it, no overlaps, and together nearly all of it.
bool tilesFill(int expected) {
  auto* wm = wm::WindowManager::instance();
  const auto tiles = tiledWindows();
  if (tiles.size() != expected) {
    qInfo("selftest:   %d tiled, expected %d", int(tiles.size()), expected);
    return false;
  }
  const QRect area = wm->tilingArea(wm->activeWorkspace(), nullptr);
  qint64 covered = 0;
  for (int i = 0; i < tiles.size(); i++) {
    const QRect a = visibleOf(tiles[i].hwnd);
    qInfo("selftest:   tile %d at %d,%d %dx%d", i, a.x(), a.y(), a.width(), a.height());
    if (!area.adjusted(-2, -2, 2, 2).contains(a)) return false;
    for (int j = i + 1; j < tiles.size(); j++) {
      if (a.adjusted(2, 2, -2, -2).intersects(visibleOf(tiles[j].hwnd))) return false;
    }
    covered += qint64(a.width()) * a.height();
  }
  return covered > qint64(area.width()) * area.height() * 9 / 10;
}

void runTilingTest() {
  auto* wm = wm::WindowManager::instance();
  auto* hypr = qs::Hyprland::instance();
  qInfo("selftest: tiling, %d managed window(s)", int(wm->windows().size()));
  if (wm->windows().size() != 3) {
    qWarning("selftest: FAIL expected three managed test windows");
    QGuiApplication::quit();
    return;
  }
  const HWND first = wm->windows().first().hwnd;
  auto before = std::make_shared<QRect>();

  struct TStep {
    std::function<void()> act;
    std::function<bool()> check;
    QString expect;
  };
  auto dispatch = [hypr](const char* request) { return [hypr, request] { hypr->dispatch(QString::fromLatin1(request)); }; };
  auto remember = [first, before](std::function<void()> act) {
    return [first, before, act] {
      *before = visibleOf(first);
      act();
    };
  };
  auto steps = std::make_shared<QList<TStep>>(QList<TStep>{
      {[wm] { wm->setLayout(wm->activeWorkspace(), QStringLiteral("dwindle")); }, [] { return tilesFill(3); },
       QStringLiteral("dwindle tiles the three windows over the work area")},
      {[wm, first] { wm->activate(first); }, [wm, first] { return wm->activeWindow() == first; },
       QStringLiteral("first test window active")},
      {remember(dispatch("hl.dsp.window.resize({ x = 100, y = 0, relative = true })")),
       [first, before] { return qAbs(visibleOf(first).width() - before->width()) >= 50 && tilesFill(3); },
       QStringLiteral("resize by 100 changes its width")},
      {remember([wm, hypr, first] {
         // Toward the middle of the area, where its neighbour is.
         const bool right = visibleOf(first).center().x() > wm->tilingArea(wm->activeWorkspace(), nullptr).center().x();
         hypr->dispatch(right ? QStringLiteral("hl.dsp.window.swap({ direction = \"l\" })")
                              : QStringLiteral("hl.dsp.window.swap({ direction = \"r\" })"));
       }),
       [first, before] { return visibleOf(first) != *before && tilesFill(3); }, QStringLiteral("swap toward its neighbour moves it")},
      {remember(dispatch("hl.dsp.layout(\"togglesplit\")")), [first, before] { return visibleOf(first) != *before && tilesFill(3); },
       QStringLiteral("togglesplit changes its split, tiles still fill")},
      {dispatch("hl.dsp.window.float({ action = \"toggle\" })"), [] { return tilesFill(2); },
       QStringLiteral("float: the other two fill the area")},
      {dispatch("hl.dsp.window.float({ action = \"toggle\" })"), [] { return tilesFill(3); },
       QStringLiteral("tile again: three tiles")},
      {remember(dispatch("hl.dsp.window.fullscreen({ mode = \"fullscreen\" })")),
       [first] {
         RECT r{};
         HMONITOR m = MonitorFromWindow(first, MONITOR_DEFAULTTONEAREST);
         MONITORINFO mi{sizeof(mi)};
         GetMonitorInfoW(m, &mi);
         r = mi.rcMonitor;
         return visibleOf(first) == QRect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1));
       },
       QStringLiteral("fullscreen covers the monitor")},
      {dispatch("hl.dsp.window.fullscreen({ mode = \"fullscreen\" })"), [first, before] { return visibleOf(first) == *before; },
       QStringLiteral("fullscreen again: back in its tile")},
      {dispatch("hl.dsp.window.close()"), [] { return tilesFill(2); }, QStringLiteral("close: the other two fill the area")},
      {{}, {}, QStringLiteral("quit")},
  });

  auto index = std::make_shared<int>(0);
  auto failures = std::make_shared<int>(0);
  auto pending = std::make_shared<bool>(false);
  auto* timer = new QTimer(qGuiApp);
  timer->setInterval(900);
  QObject::connect(timer, &QTimer::timeout, [=] {
    if (*pending) {
      const bool ok = steps->at(*index).check();
      *failures += !ok;
      qInfo("selftest: %s %s", ok ? "PASS" : "FAIL", qPrintable(steps->at(*index).expect));
      *pending = false;
      ++*index;
    }
    if (*index >= steps->size() - 1) {
      timer->stop();
      qInfo("selftest: done, %d failure(s)", *failures);
      QGuiApplication::quit();
      return;
    }
    steps->at(*index).act();
    *pending = true;
  });
  timer->start();
}

// A window its app hides (to a tray icon) while it sits cloaked on another workspace:
// it must leave the layout, not stay there as an empty tile, and showing it again
// brings it back on the workspace in view. Two test windows; the one titled "ghost"
// plays the app.
void runGhostTest() {
  auto* wm = wm::WindowManager::instance();
  auto* hypr = qs::Hyprland::instance();
  HWND ghost = nullptr;
  for (const auto& w : wm->windows()) {
    if (w.title.contains(QLatin1String("ghost"))) ghost = w.hwnd;
  }
  qInfo("selftest: ghost, %d managed window(s)", int(wm->windows().size()));
  if (wm->windows().size() != 2 || !ghost) {
    qWarning("selftest: FAIL expected two managed test windows, one titled ghost");
    QGuiApplication::quit();
    return;
  }
  auto managed = [wm](HWND h) {
    for (const auto& w : wm->windows()) {
      if (w.hwnd == h) return true;
    }
    return false;
  };
  auto workspaceOf = [wm](HWND h) {
    for (const auto& w : wm->windows()) {
      if (w.hwnd == h) return w.workspace;
    }
    return 0;
  };
  auto tiledOnActive = [wm] {
    int n = 0;
    for (const auto& w : wm->windows()) n += w.tiled && w.workspace == wm->activeWorkspace();
    return n;
  };
  struct TStep {
    std::function<void()> act;
    std::function<bool()> check;
    QString expect;
  };
  auto steps = std::make_shared<QList<TStep>>(QList<TStep>{
      {[wm] { wm->setLayout(wm->activeWorkspace(), QStringLiteral("dwindle")); }, [] { return tilesFill(2); },
       QStringLiteral("dwindle tiles the two windows")},
      {[wm, ghost] { wm->activate(ghost); }, [wm, ghost] { return wm->activeWindow() == ghost; },
       QStringLiteral("ghost is the active window")},
      {[hypr] { hypr->dispatch(QStringLiteral("o.workspaces.move_window(3, false)")); },
       [=] { return workspaceOf(ghost) == 3 && tiledOnActive() == 1; }, QStringLiteral("ghost moved silently to 3: one tile left on 1")},
      {[ghost] { ShowWindow(ghost, SW_HIDE); }, [=] { return !managed(ghost); },
       QStringLiteral("its app hides it while cloaked: it leaves the layout")},
      {[hypr] { hypr->dispatch(QStringLiteral("hl.dsp.focus({ workspace = \"3\" })")); }, [=] { return tiledOnActive() == 0; },
       QStringLiteral("workspace 3 holds no empty tile")},
      {[hypr] { hypr->dispatch(QStringLiteral("hl.dsp.focus({ workspace = \"1\" })")); }, [] { return tilesFill(1); },
       QStringLiteral("back on 1: the other window fills it")},
      {[ghost] { ShowWindow(ghost, SW_SHOWNA); }, [=] {
         DWORD cloaked = 0;
         DwmGetWindowAttribute(ghost, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
         return !cloaked && managed(ghost) && tilesFill(2);
       },
       QStringLiteral("shown again: it comes back on the workspace in view")},
      {{}, {}, QStringLiteral("quit")},
  });

  // ghost-exit: quit while the app still hides it. Whoever runs the test checks from
  // outside that our cloak came off.
  if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("ghost-exit")) {
    steps->erase(steps->begin() + 4, steps->end() - 1);
  }
  auto index = std::make_shared<int>(0);
  auto failures = std::make_shared<int>(0);
  auto pending = std::make_shared<bool>(false);
  auto* timer = new QTimer(qGuiApp);
  timer->setInterval(900);
  QObject::connect(timer, &QTimer::timeout, [=] {
    if (*pending) {
      const bool ok = steps->at(*index).check();
      *failures += !ok;
      qInfo("selftest: %s %s", ok ? "PASS" : "FAIL", qPrintable(steps->at(*index).expect));
      *pending = false;
      ++*index;
    }
    if (*index >= steps->size() - 1) {
      timer->stop();
      qInfo("selftest: done, %d failure(s)", *failures);
      QGuiApplication::quit();
      return;
    }
    steps->at(*index).act();
    *pending = true;
  });
  timer->start();
}

// Shell-cloaked (DWM_CLOAKED_SHELL): how the WM hides other workspaces' windows.
bool isCloakedForTest(HWND hwnd) {
  DWORD cloaked = 0;
  return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

// Focus follows the mouse, but not onto the windows beneath an open special workspace.
// Two test windows: "pad" goes to the scratchpad, "under" stays on the workspace.
void runSpecialHoverTest() {
  auto* wm = wm::WindowManager::instance();
  auto* hypr = qs::Hyprland::instance();
  HWND pad = nullptr, under = nullptr;
  for (const auto& w : wm->windows()) {
    if (w.title.contains(QLatin1String("pad"))) pad = w.hwnd;
    else if (w.title.contains(QLatin1String("under"))) under = w.hwnd;
  }
  qInfo("selftest: special hover, %d managed window(s)", int(wm->windows().size()));
  if (!pad || !under) {
    qWarning("selftest: FAIL expected test windows titled pad and under");
    QGuiApplication::quit();
    return;
  }
  // A point on "under" outside the special workspace's area (that is inset from the edges).
  auto hoverUnder = [under] {
    const QRect r = visibleOf(under);
    const POINT points[2] = {{r.left() + 8, r.center().y()}, {r.left() + 12, r.center().y() + 4}};
    for (const POINT& p : points) {
      INPUT in{};
      in.type = INPUT_MOUSE;
      in.mi.dx = LONG(p.x * 65535.0 / (GetSystemMetrics(SM_CXSCREEN) - 1));
      in.mi.dy = LONG(p.y * 65535.0 / (GetSystemMetrics(SM_CYSCREEN) - 1));
      in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
      SendInput(1, &in, sizeof(in));
      Sleep(60);
    }
  };
  auto hoverPad = [pad] {
    const QRect r = visibleOf(pad);
    for (int dx : {0, 6}) {
      INPUT in{};
      in.type = INPUT_MOUSE;
      in.mi.dx = LONG((r.center().x() + dx) * 65535.0 / (GetSystemMetrics(SM_CXSCREEN) - 1));
      in.mi.dy = LONG(r.center().y() * 65535.0 / (GetSystemMetrics(SM_CYSCREEN) - 1));
      in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
      SendInput(1, &in, sizeof(in));
      Sleep(60);
    }
  };
  struct TStep {
    std::function<void()> act;
    std::function<bool()> check;
    QString expect;
  };
  auto steps = std::make_shared<QList<TStep>>(QList<TStep>{
      {[wm, pad] { wm->activate(pad); }, [wm, pad] { return wm->activeWindow() == pad; }, QStringLiteral("pad is the active window")},
      {hoverUnder, [under] { return GetForegroundWindow() == under; }, QStringLiteral("no scratchpad: hovering under focuses it")},
      {[wm, pad] { wm->activate(pad); }, [wm, pad] { return wm->activeWindow() == pad; }, QStringLiteral("pad active again")},
      {[hypr] { hypr->dispatch(QStringLiteral("hl.dsp.window.move({ workspace = \"special:scratchpad\", follow = false })")); },
       [] { return true; }, QStringLiteral("pad moved to the scratchpad")},
      {[hypr] { hypr->dispatch(QStringLiteral("hl.dsp.workspace.toggle_special(\"scratchpad\")")); }, [pad] { return IsWindowVisible(pad); },
       QStringLiteral("scratchpad shown")},
      {[wm, pad, hoverPad] { hoverPad(); wm->activate(pad); }, [pad] { return GetForegroundWindow() == pad; }, QStringLiteral("pad has the focus")},
      {hoverUnder, [pad] { return GetForegroundWindow() == pad; }, QStringLiteral("scratchpad open: hovering the window beneath leaves the focus on pad")},
      {[] {}, [] {
         HWND dim = FindWindowW(L"WinakaseSpecialDim", nullptr);
         return dim && IsWindowVisible(dim);
       },
       QStringLiteral("the workspace beneath is dimmed")},
      {[under] {
         // A click on the dim, over the window beneath: closes the scratchpad.
         const QRect r = visibleOf(under);
         INPUT in[3]{};
         in[0].type = in[1].type = in[2].type = INPUT_MOUSE;
         in[0].mi.dx = LONG((r.left() + 10) * 65535.0 / (GetSystemMetrics(SM_CXSCREEN) - 1));
         in[0].mi.dy = LONG(r.center().y() * 65535.0 / (GetSystemMetrics(SM_CYSCREEN) - 1));
         in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
         in[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
         in[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;
         SendInput(3, in, sizeof(INPUT));
       },
       [pad] {
         HWND dim = FindWindowW(L"WinakaseSpecialDim", nullptr);
         return !IsWindowVisible(pad) || isCloakedForTest(pad) ? !(dim && IsWindowVisible(dim)) : false;
       },
       QStringLiteral("a click on the dim closes the scratchpad")},
      {{}, {}, QStringLiteral("quit")},
  });

  auto index = std::make_shared<int>(0);
  auto failures = std::make_shared<int>(0);
  auto pending = std::make_shared<bool>(false);
  auto* timer = new QTimer(qGuiApp);
  timer->setInterval(900);
  QObject::connect(timer, &QTimer::timeout, [=] {
    if (*pending) {
      const bool ok = steps->at(*index).check();
      *failures += !ok;
      qInfo("selftest: %s %s", ok ? "PASS" : "FAIL", qPrintable(steps->at(*index).expect));
      *pending = false;
      ++*index;
    }
    if (*index >= steps->size() - 1) {
      timer->stop();
      qInfo("selftest: done, %d failure(s)", *failures);
      QGuiApplication::quit();
      return;
    }
    steps->at(*index).act();
    *pending = true;
  });
  timer->start();
}

} // namespace

// The arithmetic of several monitors: no window and no second screen needed.
static void runMonitorsTest() {
  int failures = 0;
  const auto check = [&](const char* what, bool ok) {
    failures += !ok;
    qInfo("selftest: %s %s", ok ? "PASS" : "FAIL", what);
  };
  QHash<QString, int> seen;
  const QString a = QStringLiteral("A"), b = QStringLiteral("B"), n = QStringLiteral("N"), r = QStringLiteral("remote");
  auto plan = wm::planBlocks({a, b}, {}, seen);
  check("two at the start: blocks 0 and 1", plan.blocks == QHash<QString, int>{{a, 0}, {b, 1}});
  auto one = wm::planBlocks({b}, plan.blocks, seen);
  check("the first unplugged: the other keeps its block", one.blocks == QHash<QString, int>{{b, 1}});
  check("it is back: its own block", wm::planBlocks({a, b}, one.blocks, seen).blocks == QHash<QString, int>{{a, 0}, {b, 1}});
  auto remote = wm::planBlocks({r}, plan.blocks, seen);
  check("a remote session takes the first one's place", remote.blocks == QHash<QString, int>{{r, 0}} && remote.replaces.value(r) == a);
  check("and gives it back", wm::planBlocks({b, a}, remote.blocks, seen).blocks == QHash<QString, int>{{a, 0}, {b, 1}});
  check("a new one for one that went", wm::planBlocks({a, n}, plan.blocks, seen).blocks == QHash<QString, int>{{a, 0}, {n, 1}});
  check("a third gets a block of its own", wm::planBlocks({n, a, b}, plan.blocks, seen).blocks.value(n) == 2);

  using qs::arrange::carry;
  // A notebook at 200% left of a 4K monitor at 150%, level at the bottom.
  const QList<QRect> physical{{0, 760, 2800, 1400}, {2800, 0, 3840, 2160}};
  const auto logical = carry(physical, {{1400, 700}, {2560, 1440}});
  check("to logical pixels: touching, level at the bottom", logical[1] == QRect(1400, 760 + 700 - 1440, 2560, 1440) && logical[0].topLeft() == QPoint(0, 760));
  const auto again = carry(logical, {{2800, 1400}, {3840, 2160}});
  check("and back again", again[1].topLeft() - again[0].topLeft() == QPoint(2800, -760));
  const auto above = carry({{0, 0, 1920, 1080}, {0, -1440, 2560, 1440}, {1920, 0, 1080, 1920}}, {{1920, 1080}, {1280, 720}, {1080, 1920}});
  check("three: above and to the right stay so", above[1] == QRect(0, -720, 1280, 720) && above[2] == QRect(1920, 0, 1080, 1920));
  check("a gap is closed", carry({{0, 0, 100, 100}, {150, 0, 100, 100}}, {{100, 100}, {100, 100}})[1].topLeft() == QPoint(100, 0));
  using qs::arrange::panelScale;
  check("150% is the panel's 1.6", qFuzzyCompare(panelScale(1.5, 3840, 2160), 1.6));
  check("200% stays 2, 175% itself", panelScale(2, 2880, 1800) == 2 && panelScale(1.75, 3840, 2160) == 1.75);
  qInfo("selftest: done, %d failure(s)", failures);
  QGuiApplication::quit();
}

// With two test monitors (WINAKASE_TEST_MONITORS): the monitor in use is the pointer's, also
// where it has no windows. No pointer is moved and no window is touched.
static void runPointerTest() {
  auto* wm = wm::WindowManager::instance();
  int failures = 0;
  const auto live = wm::liveMonitors();
  const auto named = [wm] { return wm->monitors()[wm->focusedMonitor()].name; };
  const auto to = [&](const QPoint& p, const QString& expected, const char* what) {
    wm->focusUnderPointer(POINT{p.x(), p.y()});
    const bool ok = named() == expected;
    failures += !ok;
    qInfo("selftest: %s %s", ok ? "PASS" : "FAIL", what);
  };
  if (live.size() != 2 || wm->monitors().size() != 2) {
    qWarning("selftest: FAIL needs two monitors, has %d", int(wm->monitors().size()));
  } else {
    to(live[1].full.center(), live[1].name, "pointer on the second monitor: it is in use");
    to(live[1].full.topLeft() + QPoint(5, 5), live[1].name, "still there");
    to(live[0].full.center(), live[0].name, "back on the first");
    to(live[1].full.center(), live[1].name, "and over again");
    wm->focusSlot(3);
    const auto& m = wm->monitors()[wm->focusedMonitor()];
    const bool own = m.name == live[1].name && m.activeWorkspace % 10 == 3 && wm->monitors()[1 - wm->focusedMonitor()].activeWorkspace % 10 == 1;
    failures += !own;
    qInfo("selftest: %s workspace 3 there leaves the other monitor on 1", own ? "PASS" : "FAIL");
  }
  qInfo("selftest: done, %d failure(s)", failures);
  QGuiApplication::quit();
}

void runSelfTest() {
  if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("pointer")) return runPointerTest();
  if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("monitors")) return runMonitorsTest();
  if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("tile")) {
    runTilingTest();
    return;
  }
  if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("special-hover")) {
    runSpecialHoverTest();
    return;
  }
  if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("ghost") || qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("ghost-exit")) {
    runGhostTest();
    return;
  }
  auto* wm = wm::WindowManager::instance();
  auto* hypr = qs::Hyprland::instance();
  const QString mon = wm->monitors().isEmpty() ? QString() : wm->monitors().first().name;
  qInfo("selftest: %d managed window(s), monitor %s", int(wm->windows().size()), qPrintable(mon));
  if (wm->windows().size() != 1) {
    qWarning("selftest: FAIL expected exactly one managed test window");
    QGuiApplication::quit();
    return;
  }
  const HWND hwnd = wm->windows().first().hwnd;

  auto steps = std::make_shared<QList<Step>>(QList<Step>{
      {QStringLiteral("o.workspaces.focus(2, \"%1\")").arg(mon), [] { return !testVisible() && focusedWorkspace() == 2; },
       QStringLiteral("workspace 2 shown, test window hidden")},
      {QStringLiteral("hl.dsp.focus({ workspace = \"1\" })"), [] { return testVisible() && focusedWorkspace() == 1; },
       QStringLiteral("back on 1, test window visible")},
      {QStringLiteral("activate"), [hwnd] { return wm::WindowManager::instance()->activeWindow() == hwnd; },
       QStringLiteral("test window is the active window")},
      {QStringLiteral("o.workspaces.move_window(3, false)"), [] { return !testVisible() && testWorkspace() == 3 && focusedWorkspace() == 1; },
       QStringLiteral("moved silently to 3: hidden, still on 1")},
      {QStringLiteral("hl.dsp.focus({ workspace = \"m+1\" })"), [] { return testVisible() && focusedWorkspace() == 3; },
       QStringLiteral("m+1 goes to the next occupied workspace (3)")},
      {QStringLiteral("workspace previous_per_monitor"), [] { return !testVisible() && focusedWorkspace() == 1; },
       QStringLiteral("previous_per_monitor returns to 1")},
      {QStringLiteral("hyprctl"), [] { return qs::Hyprland::instance()->json(QStringLiteral("workspaces")).contains("\"id\":3"); },
       QStringLiteral("hyprctl -j workspaces lists workspace 3")},
      {QStringLiteral("quit"), [] { return true; }, QStringLiteral("restore on exit")},
  });

  auto index = std::make_shared<int>(0);
  auto failures = std::make_shared<int>(0);
  auto* timer = new QTimer(qGuiApp);
  timer->setInterval(700);
  auto pendingCheck = std::make_shared<bool>(false);
  QObject::connect(timer, &QTimer::timeout, [=] {
    if (*pendingCheck) {
      const Step& step = steps->at(*index);
      const bool ok = step.check();
      *failures += !ok;
      qInfo("selftest: %s %s", ok ? "PASS" : "FAIL", qPrintable(step.expect));
      if (qEnvironmentVariable("WINAKASE_SELFTEST") == QLatin1String("kill")) {
        qInfo("selftest: killing the process with the test window hidden");
        TerminateProcess(GetCurrentProcess(), 9); // no cleanup at all: only the journal survives
      }
      *pendingCheck = false;
      ++*index;
    }
    if (*index >= steps->size() - 1) {
      timer->stop();
      qInfo("selftest: done, %d failure(s)", *failures);
      QGuiApplication::quit();
      return;
    }
    const Step& step = steps->at(*index);
    if (step.dispatch == QLatin1String("activate")) SetForegroundWindow(hwnd);
    else if (step.dispatch != QLatin1String("hyprctl")) hypr->dispatch(step.dispatch);
    *pendingCheck = true;
  });
  timer->start();
}

} // namespace winakase
