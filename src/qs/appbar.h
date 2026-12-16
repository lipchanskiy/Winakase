#pragma once

#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QWindow>

namespace winakase::qs {

// Reserves a screen edge through the shell AppBar API so maximized windows
// stay clear of the bar: the Windows equivalent of a layer-shell exclusive zone.
class AppBar {
public:
  enum class Edge { Left, Top, Right, Bottom };

  explicit AppBar(QWindow* window);
  ~AppBar();

  // `rect` is the reserved area in logical (Qt) coordinates on `screen`.
  // Returns the rect Windows granted, again in logical coordinates.
  QRect reserve(Edge edge, const QRect& rect, QScreen* screen);
  void release();

  // Shell notifications for our appbars (ABN_*), dispatched from a native event filter.
  bool handleCallback(quintptr wParam, qintptr lParam);
  static AppBar* forWindow(quintptr hwnd);
  static unsigned callbackMessage();

  // Moves (and if needed shortens) a window that reaches under a reserved edge. Windows
  // does this itself when the work area changes; this covers what it doesn't: a window
  // that opens at a remembered position under the bar.
  static void fitToWorkArea(quintptr hwnd);
  // The WM has a full-screen window on a shown workspace: every bar steps below it
  // (Hyprland's fullscreen hides the bar) until it is gone.
  static void setWmFullscreen(bool on);
  // Layer-shell background and bottom windows (wallpaper, ...) go right above Explorer's
  // desktop and under every app window. Called when one is shown (0: just restack) and
  // whenever the desktop came up (it does when activated or a workspace is empty).
  static void sinkToDesktop(quintptr hwnd = 0, bool background = false);
  // `work` (physical pixels) less the edges our bars reserve on that monitor, whether or
  // not Windows has applied them to its work area yet (Explorer can take seconds).
  static QRect clampToBars(const QRect& monitor, QRect work);

private:
  QWindow* mWindow;
  bool mRegistered = false;
  bool mSteppedDown = false;
  void stepDown(bool down);
  Edge mEdge = Edge::Top;
  QRect mRect;
  QPointer<QScreen> mScreen;
};

} // namespace winakase::qs
