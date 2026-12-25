// What Omarchy's looknfeel.lua gives windows to look at: a border around each, and tiles
// that slide to their places.

#include "wm.h"

#include <QDateTime>
#include <QEasingCurve>
#include <QScreen>

#include <dwmapi.h>

namespace winakase::wm {
namespace {

// looknfeel.lua: speeds are in tenths of a second.
constexpr int kBorderMs = 431, kWindowsMs = 303;

double easeOutQuint(double t) {
  static const QEasingCurve curve = [] {
    QEasingCurve c(QEasingCurve::BezierSpline);
    c.addCubicBezierSegment({0.23, 1}, {0.32, 1}, {1, 1});
    return c;
  }();
  return curve.valueForProgress(qBound(0.0, t, 1.0));
}

bool cloaked(HWND hwnd) {
  DWORD how = 0;
  return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &how, sizeof(how))) && how;
}

} // namespace

// Not over a remote session, where every step is a picture to send, nor when Windows'
// own "Animation effects" are off.
bool WindowManager::animated() const {
  if (!animationsOn()) return false;
  static const bool always = qEnvironmentVariableIsSet("WINAKASE_ANIMATE");
  if (always) return true;
  BOOL on = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
  return on && !GetSystemMetrics(SM_REMOTESESSION);
}

void WindowManager::startMotion() {
  if (!mMotionTimer) {
    mMotionTimer = new QTimer(this);
    mMotionTimer->setTimerType(Qt::PreciseTimer);
    connect(mMotionTimer, &QTimer::timeout, this, &WindowManager::motionStep);
  }
  if (mMotionTimer->isActive()) return;
  const auto& m = mMonitors.value(mFocusedMonitor);
  mMotionTimer->start(qBound(6, qRound(1000 / qMax(30.0, m.screen ? m.screen->refreshRate() : 60.0)), 17));
}

void WindowManager::motionStep() {
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  for (auto it = mSlides.begin(); it != mSlides.end();) {
    const double t = double(now - it->since) / kWindowsMs;
    const auto w = mWindows.constFind(it.key());
    const bool gone = w == mWindows.cend() || w->hiddenByUs || w->inMoveSize || mDrag.hwnd == it.key() || IsIconic(it.key()) || IsZoomed(it.key());
    if (!gone) {
      const double eased = easeOutQuint(t);
      const QPoint at = t >= 1 ? it->to : it->from + QPoint(qRound((it->to.x() - it->from.x()) * eased), qRound((it->to.y() - it->from.y()) * eased));
      SetWindowPos(it.key(), nullptr, at.x(), at.y(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
    if (gone || t >= 1) it = mSlides.erase(it);
    else ++it;
  }
  bool fading = false;
  for (auto& [hwnd, frame] : mFrames) {
    if (!frame.since) continue;
    const double t = double(now - frame.since) / kBorderMs, goal = frame.active ? 1 : 0;
    frame.border.paint(mActiveBorder, mInactiveBorder, t >= 1 ? goal : frame.from + (goal - frame.from) * easeOutQuint(t));
    if (t >= 1) frame.since = 0;
    else fading = true;
  }
  if (mSlides.isEmpty() && !fading) mMotionTimer->stop();
}

// A tile on its way: `at` is where its window rectangle ends, its size already set.
bool WindowManager::slide(const Window& w, QPoint at) {
  RECT r{};
  if (!animated() || w.hiddenByUs || w.placing || w.inMoveSize || mSwitching || mDrag.hwnd || !IsWindowVisible(w.hwnd) || IsHungAppWindow(w.hwnd) ||
      !GetWindowRect(w.hwnd, &r))
    return false;
  const QPoint from(r.left, r.top);
  if (const auto s = mSlides.constFind(w.hwnd); s != mSlides.cend() && s->to == at) return true; // on its way there
  if ((at - from).manhattanLength() < 8) return false;
  mSlides.insert(w.hwnd, {from, at, QDateTime::currentMSecsSinceEpoch()});
  startMotion();
  return true;
}

// ---------------------------------------------------------------- borders

bool WindowManager::framed(const Window& w) const {
  // None on a full-screen or maximized window or a hidden one, nor in the console.
  return mRules.look().border > 0 && !mNoGaps && !w.hiddenByUs && !w.groupHidden && !w.placing && w.fullscreen != 1 && !w.rule.noBorder && !isConsole(w.workspace) &&
         IsWindowVisible(w.hwnd) && !IsIconic(w.hwnd) && !(IsZoomed(w.hwnd) && !w.tiled) && !cloaked(w.hwnd) && (w.tiled || !coversMonitor(w.hwnd));
}

void WindowManager::frameWindow(const Window& w) {
  if (!framed(w)) {
    mFrames.erase(w.hwnd);
    return;
  }
  const bool active = w.hwnd == mActive;
  auto found = mFrames.find(w.hwnd);
  const bool fresh = found == mFrames.end();
  if (fresh) found = mFrames.try_emplace(w.hwnd).first;
  Frame& frame = found->second;
  frame.border.show(w.hwnd, visibleRect(w.hwnd), qMax(1, qRound(mRules.look().border * scaleOf(monitorIndexOf(w.hwnd)))));
  if (!fresh && frame.active == active) return;
  frame.active = active;
  if (fresh || !animated()) {
    frame.since = 0;
    frame.border.paint(mActiveBorder, mInactiveBorder, active ? 1 : 0);
    return;
  }
  frame.from = frame.border.share();
  frame.since = QDateTime::currentMSecsSinceEpoch();
  startMotion();
}

void WindowManager::refreshBorder() {
  for (auto it = mFrames.begin(); it != mFrames.end();) it = mWindows.contains(it->first) ? std::next(it) : mFrames.erase(it);
  for (auto& w : mWindows) {
    applyOpacity(w); // the one with the focus shows less through
    frameWindow(w);
  }
}

} // namespace winakase::wm
