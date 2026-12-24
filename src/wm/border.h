#pragma once

// Hyprland's window border: a frame of `thickness` pixels around a window, drawn by four
// click-through strips of our own stacked right above it. (DWM's own border colour is one
// pixel at most and not ours to set on other apps' windows.)

#include <QColor>
#include <QList>
#include <QRect>
#include <QString>

#include <windows.h>

namespace winakase::wm {

// "rgba(26a269ee) rgba(2ec27eee) 45deg", as Hyprland's themes have it.
struct Gradient {
  QList<QColor> colors; // with their alpha
  int angle = 0;
  static Gradient parse(const QString& text);
  QColor at(double x, double y, const QRect& in) const;
};

class Border {
public:
  Border();
  ~Border();
  Border(const Border&) = delete;
  Border& operator=(const Border&) = delete;

  // Frames `target` (visible bounds `rect`, physical pixels) right above it.
  void show(HWND target, const QRect& rect, int thickness);
  // 0: `inactive`, 1: `active`, between them on the way from one to the other.
  void paint(const Gradient& active, const Gradient& inactive, double share);
  double share() const { return mShare; }

private:
  struct Strip {
    HWND hwnd = nullptr;
    QRect rect;
    COLORREF from = 0, to = 0; // left to right, or top to bottom
    int alpha = -1;
  };
  static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  Strip mStrips[4];
  QRect mFrame;
  Gradient mActive, mInactive;
  double mShare = -1;
  bool mTopmost = false;
};

} // namespace winakase::wm
