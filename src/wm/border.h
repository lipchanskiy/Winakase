#pragma once

// Hyprland's active border: a frame of `thickness` pixels around the active window,
// drawn by four click-through strips of our own stacked right above it. (DWM's own
// border colour is one pixel at most and not ours to set on other apps' windows.)

#include <QRect>

#include <windows.h>

namespace winakase::wm {

class ActiveBorder {
public:
  ActiveBorder();
  ~ActiveBorder();

  void setColor(COLORREF color);
  // Frames `target` (visible bounds `rect`, physical pixels); nullptr hides the frame.
  void show(HWND target, const QRect& rect, int thickness);
  void hide();

private:
  HWND mStrips[4] = {};
  bool mShown = false;
};

} // namespace winakase::wm
