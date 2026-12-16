#pragma once

// Hyprland's dwindle layout: a binary tree per workspace. A new window splits the
// focused one (side by side when that is wider than tall, stacked otherwise) and goes
// to the right / bottom, as Omarchy configures it (force_split = 2, preserve_split).

#include <QHash>
#include <QList>
#include <QPair>
#include <QRect>
#include <QSize>

#include <functional>
#include <memory>

#include <windows.h>

#include "tiler.h"

namespace winakase::wm {

class Dwindle : public Tiler {
public:
  bool contains(HWND hwnd) const override { return find(hwnd) != nullptr; }
  bool isEmpty() const override { return !mRoot; }
  QList<HWND> windows() const override;

  // Splits `target` (or, when it is not in the tree, the most recently inserted window).
  void insert(HWND hwnd, HWND target, const QRect& area, int gap) override;
  void remove(HWND hwnd) override;
  void swap(HWND a, HWND b) override;
  void replace(HWND old, HWND now) override;
  void toggleSplit(HWND hwnd) override;
  // Grows the window by dx / dy pixels by moving the nearest split of each orientation.
  void resize(HWND hwnd, int dx, int dy, const QRect& area, int gap) override;
  // Moves the window's right (or left) and bottom (or top) edge by dx / dy pixels, the
  // way a mouse drags it: the edge follows the cursor.
  // False when no split has that edge (the window's side is the area's edge).
  bool moveEdges(HWND hwnd, int dx, int dy, bool right, bool bottom, const QRect& area, int gap) override;

  // Each window's rectangle in `area`, with `gap` pixels between neighbours. Splits
  // give each side at least the minimum size of the windows in it (as far as the area
  // allows): Windows apps, unlike Wayland clients, refuse to shrink below that.
  QList<QPair<HWND, QRect>> layout(const QRect& area, int gap) const override;
  // The smallest area the whole tree fits in.
  QSize minimum(int gap) const;

private:
  struct Node {
    HWND hwnd = nullptr; // leaf when set
    std::unique_ptr<Node> a, b;
    Node* parent = nullptr;
    bool sideBySide = true;
    double ratio = 0.5;
    mutable QRect rect;
  };

  Node* find(HWND hwnd) const;
  static Node* find(Node* node, HWND hwnd);
  static void place(const Node* node, const QRect& rect, int gap, QList<QPair<HWND, QRect>>& out, bool reorient = false);
  static QSize minimum(const Node* node, int gap);
  static void collect(const Node* node, QList<HWND>& out);

  std::unique_ptr<Node> mRoot;
  HWND mLastInserted = nullptr;
};

} // namespace winakase::wm
