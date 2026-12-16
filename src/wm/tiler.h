#pragma once

// What a tiled layout does with a workspace's tiles: Hyprland's dwindle (dwindle.h)
// and scrolling (scrolling.h) layouts behind one interface.

#include <QList>
#include <QPair>
#include <QRect>
#include <QSize>

#include <functional>

#include <windows.h>

namespace winakase::wm {

class Tiler {
public:
  virtual ~Tiler() = default;
  virtual bool contains(HWND hwnd) const = 0;
  virtual bool isEmpty() const = 0;
  virtual QList<HWND> windows() const = 0;

  // Next to `target` (or, when it is not here, the most recently inserted window).
  virtual void insert(HWND hwnd, HWND target, const QRect& area, int gap) = 0;
  virtual void remove(HWND hwnd) = 0;
  virtual void swap(HWND a, HWND b) = 0;
  // `now` takes `old`'s place (a group showing another of its windows).
  virtual void replace(HWND old, HWND now) = 0;
  virtual void toggleSplit(HWND hwnd) = 0;
  // Grows the window by dx / dy pixels.
  virtual void resize(HWND hwnd, int dx, int dy, const QRect& area, int gap) = 0;
  // Moves the window's right (or left) and bottom (or top) edge by dx / dy pixels, the
  // way a mouse drags it. False when it has no such edge to move.
  virtual bool moveEdges(HWND hwnd, int dx, int dy, bool right, bool bottom, const QRect& area, int gap) = 0;

  // Each window's rectangle in `area`, with `gap` pixels between neighbours. A
  // rectangle outside `area` is a window scrolled out of view.
  virtual QList<QPair<HWND, QRect>> layout(const QRect& area, int gap) const = 0;
  // The window next to `from` in a direction (l r u d) by the layout's own order;
  // nullptr to fall back to the nearest one on screen.
  virtual HWND neighbour(HWND from, QChar dir) const { Q_UNUSED(from); Q_UNUSED(dir); return nullptr; }
  // The focus moved to `hwnd`: true when the view moved with it (scrolling).
  virtual bool reveal(HWND hwnd, const QRect& area, int gap) { Q_UNUSED(hwnd); Q_UNUSED(area); Q_UNUSED(gap); return false; }
  // Whether a workspace can run out of room (dwindle) or just grows (scrolling).
  virtual bool bounded() const { return true; }

  // Minimum size of a window (physical pixels); empty for none known.
  static inline std::function<QSize(HWND)> minSizeOf;
};

} // namespace winakase::wm
