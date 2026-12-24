#include "appbar.h"

#include <QGuiApplication>

#include <algorithm>

#include "wm/wm.h"


#include <dwmapi.h>

#include <QScreen>
#include <QWindow>
#include <QTimer>
#include <QtDebug>

#include <windows.h>
#include <shellapi.h>

namespace winakase::qs {

namespace {
bool gWmFullscreen = false;
}
namespace {

// Logical Qt rect -> physical pixels. Qt places each screen's logical origin at its
// physical origin, so only the offset within the screen is scaled.
RECT toPhysical(const QRect& r, QScreen* screen) {
  const qreal dpr = screen->devicePixelRatio();
  const QPoint origin = screen->geometry().topLeft();
  const QPoint nativeOrigin = origin;
  RECT out;
  out.left = LONG(nativeOrigin.x() + (r.left() - origin.x()) * dpr);
  out.top = LONG(nativeOrigin.y() + (r.top() - origin.y()) * dpr);
  out.right = LONG(nativeOrigin.x() + (r.left() + r.width() - origin.x()) * dpr);
  out.bottom = LONG(nativeOrigin.y() + (r.top() + r.height() - origin.y()) * dpr);
  return out;
}

QRect toLogical(const RECT& r, QScreen* screen) {
  const qreal dpr = screen->devicePixelRatio();
  const QPoint origin = screen->geometry().topLeft();
  const int x = origin.x() + qRound((r.left - origin.x()) / dpr);
  const int y = origin.y() + qRound((r.top - origin.y()) / dpr);
  return QRect(x, y, qRound((r.right - r.left) / dpr), qRound((r.bottom - r.top) / dpr));
}

UINT toAbe(AppBar::Edge edge) {
  switch (edge) {
  case AppBar::Edge::Left: return ABE_LEFT;
  case AppBar::Edge::Right: return ABE_RIGHT;
  case AppBar::Edge::Bottom: return ABE_BOTTOM;
  default: return ABE_TOP;
  }
}

QList<AppBar*>& registry() {
  static QList<AppBar*> bars;
  return bars;
}

RECT workArea() {
  RECT work{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  return work;
}

// The topmost visible window that covers the whole monitor of `bar`: what Windows
// calls the fullscreen app. True when that window is one of ours.
bool fullscreenWindowIsOurs(HWND bar) {
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST), &mi)) return false;
  for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
    if (w == bar || !IsWindowVisible(w) || IsIconic(w)) continue;
    // Cloaked windows (suspended store apps, windows on other virtual desktops) are
    // "visible" to USER but not on screen.
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
    RECT r{};
    GetWindowRect(w, &r);
    if (r.left > mi.rcMonitor.left || r.top > mi.rcMonitor.top || r.right < mi.rcMonitor.right ||
        r.bottom < mi.rcMonitor.bottom)
      continue;
    // The desktop covers the monitor too, and is what is left on top once a workspace
    // switch hides every window: that is no fullscreen app to step aside for.
    wchar_t cls[32] = {};
    GetClassNameW(w, cls, 32);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return true;
    qInfo("appbar: fullscreen window is [%ls]", cls);
    return false;
  }
  return false;
}

} // namespace

AppBar::AppBar(QWindow* window): mWindow(window) { registry().append(this); }

void AppBar::stepDown(bool down) {
  mSteppedDown = down;
  const HWND hwnd = reinterpret_cast<HWND>(mWindow->winId());
  SetWindowPos(hwnd, down ? HWND_BOTTOM : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void AppBar::sinkToDesktop(quintptr id, bool background) {
  if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
  // Background-layer windows first (lowest), then bottom-layer ones.
  static QList<QPair<HWND, bool>> windows;
  const auto hwnd = reinterpret_cast<HWND>(id);
  if (hwnd && std::none_of(windows.cbegin(), windows.cend(), [hwnd](const auto& p) { return p.first == hwnd; }))
    windows.append({hwnd, background});
  windows.removeIf([](const auto& p) { return !IsWindow(p.first); });
  QList<HWND> below;
  for (const auto& p : std::as_const(windows)) if (p.second) below << p.first;
  for (const auto& p : std::as_const(windows)) if (!p.second) below << p.first;
  const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
  // Each to the bottom in turn, so the first in the list ends lowest of ours;
  // then the desktop under all of them.
  for (auto i = below.size() - 1; i >= 0; i--) {
    if (IsWindowVisible(below[i])) SetWindowPos(below[i], HWND_BOTTOM, 0, 0, 0, 0, flags);
  }
  for (HWND w = FindWindowExW(nullptr, nullptr, L"WorkerW", nullptr); w; w = FindWindowExW(nullptr, w, L"WorkerW", nullptr)) {
    if (IsWindowVisible(w)) SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, flags);
  }
  if (HWND progman = FindWindowW(L"Progman", nullptr)) SetWindowPos(progman, HWND_BOTTOM, 0, 0, 0, 0, flags);
}

void AppBar::setWmFullscreen(bool on) {
  if (gWmFullscreen == on) return;
  gWmFullscreen = on;
  for (AppBar* bar : std::as_const(registry())) {
    if (bar->mSteppedDown != on) bar->stepDown(on);
  }
  qInfo("appbar: %s", on ? "full-screen window: bars step below" : "no full-screen window: bars back on top");
}

AppBar::~AppBar() {
  release();
  registry().removeAll(this);
}

unsigned AppBar::callbackMessage() {
  static const UINT message = RegisterWindowMessageW(L"WinakaseAppBarMessage");
  return message;
}

AppBar* AppBar::forWindow(quintptr hwnd) {
  for (AppBar* bar : registry()) {
    if (bar->mRegistered && bar->mWindow->handle() && quintptr(bar->mWindow->winId()) == hwnd) return bar;
  }
  return nullptr;
}

bool AppBar::handleCallback(quintptr wParam, qintptr lParam) {
  const HWND hwnd = reinterpret_cast<HWND>(mWindow->winId());
  switch (wParam) {
  case ABN_POSCHANGED:
    // Another appbar (the taskbar, say) moved or resized: claim our edge again.
    if (mScreen) reserve(mEdge, mRect, mScreen);
    return true;
  case ABN_FULLSCREENAPP: {
    // A fullscreen app (video, slides, game) opened or closed on this monitor:
    // step below it, like a layer-shell bar under a fullscreen window. Our own
    // screen-sized surfaces (a panel's click-outside catcher) count as "fullscreen"
    // to Windows too; those must not push the bar away.
    if (lParam) {
      if (fullscreenWindowIsOurs(hwnd)) return true;
      stepDown(true);
      qInfo("appbar: fullscreen app opened: bar steps below");
    } else if (mSteppedDown && !gWmFullscreen) {
      stepDown(false);
      qInfo("appbar: fullscreen app closed: bar back on top");
    }
    return true;
  }
  default:
    return false;
  }
}

void AppBar::fitToWorkArea(quintptr id) {
  const HWND hwnd = reinterpret_cast<HWND>(id);
  if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return;
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
  const RECT work = mi.rcWork;
  RECT r{};
  GetWindowRect(hwnd, &r);

  if (IsZoomed(hwnd)) {
    // A maximized window overhangs the work area by its resize frame on each side (0 for
    // apps that draw their own frame); keep that overhang, move the edges.
    const LONG inset = qMax(0L, work.left - r.left);
    const RECT want{work.left - inset, work.top - inset, work.right + inset, work.bottom + inset};
    if (qAbs(r.top - want.top) <= 1 && qAbs(r.bottom - want.bottom) <= 1 && qAbs(r.left - want.left) <= 1 &&
        qAbs(r.right - want.right) <= 1)
      return;
    SetWindowPos(hwnd, nullptr, want.left, want.top, want.right - want.left, want.bottom - want.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    return;
  }

  // Normal and snapped windows: compare the visible frame (without the invisible resize
  // border) with the work area; shift it inside, shortening only what still doesn't fit.
  RECT frame = r;
  DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame));
  LONG dy = 0, shrinkBottom = 0;
  if (frame.top < work.top && frame.bottom > mi.rcMonitor.top) dy = work.top - frame.top;
  else if (frame.bottom > work.bottom && frame.top < mi.rcMonitor.bottom && frame.top >= work.top)
    dy = -qMin(frame.top - work.top, frame.bottom - work.bottom);
  if (frame.bottom + dy > work.bottom && frame.top + dy >= work.top) shrinkBottom = frame.bottom + dy - work.bottom;
  // Only windows that reach into a reserved strip; ones past the monitor edge are the user's business.
  const bool underBar = frame.top < work.top || (frame.bottom > work.bottom && frame.bottom <= mi.rcMonitor.bottom + 1);
  if (!underBar || (dy == 0 && shrinkBottom == 0)) return;
  SetWindowPos(hwnd, nullptr, r.left, r.top + dy, r.right - r.left, r.bottom - r.top - shrinkBottom,
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}



QRect AppBar::reserve(Edge edge, const QRect& rect, QScreen* screen) {
  if (QGuiApplication::platformName() == QLatin1String("offscreen")) return rect; // a test shell: no real windows
  APPBARDATA abd{};
  abd.cbSize = sizeof(abd);
  abd.hWnd = reinterpret_cast<HWND>(mWindow->winId());

  if (!mRegistered) {
    abd.uCallbackMessage = callbackMessage();
    if (!SHAppBarMessage(ABM_NEW, &abd)) {
      qWarning("appbar: ABM_NEW failed for %s", qPrintable(mWindow->title()));
      return rect;
    }
    mRegistered = true;
  }

  // A new or moved bar changes the tiling area at once (clampToBars), before Windows
  // gets round to its work area.
  const bool moved = mEdge != edge || mRect != rect || mScreen != screen;
  mEdge = edge;
  mRect = rect;
  mScreen = screen;
  const RECT workBefore = workArea();
  abd.uEdge = toAbe(edge);
  abd.rc = toPhysical(rect, screen);
  const LONG thicknessX = abd.rc.right - abd.rc.left;
  const LONG thicknessY = abd.rc.bottom - abd.rc.top;

  // Let Windows move the proposal off other appbars, then restore our thickness.
  SHAppBarMessage(ABM_QUERYPOS, &abd);
  switch (abd.uEdge) {
  case ABE_LEFT: abd.rc.right = abd.rc.left + thicknessX; break;
  case ABE_RIGHT: abd.rc.left = abd.rc.right - thicknessX; break;
  case ABE_TOP: abd.rc.bottom = abd.rc.top + thicknessY; break;
  case ABE_BOTTOM: abd.rc.top = abd.rc.bottom - thicknessY; break;
  }
  SHAppBarMessage(ABM_SETPOS, &abd);

  // Windows itself moves maximized and normal windows on a work-area change (and back
  // when the bar goes); moving them here too only confuses its restore.
  const RECT work = workArea();
  // Tiles follow the new work area (Windows only nudges windows out of the bar's way).
  if (moved || memcmp(&work, &workBefore, sizeof(RECT)) != 0) {
    QTimer::singleShot(200, [] {
      if (auto* wm = wm::WindowManager::instance()) wm->relayoutShown();
    });
  }
  qInfo("appbar: %s edge=%u rc=%ld,%ld-%ld,%ld workarea=%ld,%ld-%ld,%ld", qPrintable(mWindow->title()), abd.uEdge,
        abd.rc.left, abd.rc.top, abd.rc.right, abd.rc.bottom, work.left, work.top, work.right, work.bottom);
  return toLogical(abd.rc, screen);
}

QRect AppBar::clampToBars(const QRect& monitor, QRect work) {
  for (AppBar* bar : registry()) {
    if (!bar->mRegistered || !bar->mScreen || bar->mSteppedDown) continue;
    const RECT r = toPhysical(bar->mRect, bar->mScreen);
    const QRect rect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1));
    if (!monitor.intersects(rect)) continue;
    switch (bar->mEdge) {
    case Edge::Top: work.setTop(qMax(work.top(), rect.bottom() + 1)); break;
    case Edge::Bottom: work.setBottom(qMin(work.bottom(), rect.top() - 1)); break;
    case Edge::Left: work.setLeft(qMax(work.left(), rect.right() + 1)); break;
    case Edge::Right: work.setRight(qMin(work.right(), rect.left() - 1)); break;
    }
  }
  return work;
}

void AppBar::release() {
  if (!mRegistered) return;
  APPBARDATA abd{};
  abd.cbSize = sizeof(abd);
  abd.hWnd = reinterpret_cast<HWND>(mWindow->winId());
  SHAppBarMessage(ABM_REMOVE, &abd);
  mRegistered = false;
}

} // namespace winakase::qs
