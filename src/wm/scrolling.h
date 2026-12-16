#pragma once

// Hyprland's scrolling layout (Omarchy: scrolling { column_width = 0.49 }): windows in
// columns on a strip wider than the screen. A new window opens as a column right of
// the focused one; the view scrolls just enough to show the focused column whole.
// Windows of a column share its height. Columns out of view are hidden by the WM
// (cloaked), not moved off screen, where they would show on the next monitor.

#include "tiler.h"

namespace winakase::wm {

class Scrolling : public Tiler {
public:
  explicit Scrolling(double columnWidth = 0.49) : mColumnWidth(columnWidth) {}

  bool contains(HWND hwnd) const override { return columnOf(hwnd) >= 0; }
  bool isEmpty() const override { return mColumns.isEmpty(); }
  QList<HWND> windows() const override;

  void insert(HWND hwnd, HWND target, const QRect& area, int gap) override;
  void remove(HWND hwnd) override;
  void swap(HWND a, HWND b) override;
  void replace(HWND old, HWND now) override;
  void toggleSplit(HWND hwnd) override;
  void resize(HWND hwnd, int dx, int dy, const QRect& area, int gap) override;
  bool moveEdges(HWND hwnd, int dx, int dy, bool right, bool bottom, const QRect& area, int gap) override;
  QList<QPair<HWND, QRect>> layout(const QRect& area, int gap) const override;
  HWND neighbour(HWND from, QChar dir) const override;
  bool reveal(HWND hwnd, const QRect& area, int gap) override;
  bool bounded() const override { return false; }

private:
  struct Column {
    QList<HWND> windows;
    QList<double> weights; // share of the column's height, one per window
    double width = 0.49;   // of the area's width
  };

  int columnOf(HWND hwnd) const;
  // Column i's left edge and width on the strip (strip x = 0 at the first column).
  int columnWidth(int i, const QRect& area) const;
  int columnLeft(int i, const QRect& area, int gap) const;
  int stripWidth(const QRect& area, int gap) const;
  void clampOffset(const QRect& area, int gap);

  QList<Column> mColumns;
  double mColumnWidth;
  int mOffset = 0; // strip x shown at the area's left edge
  HWND mLastInserted = nullptr;
};

} // namespace winakase::wm
