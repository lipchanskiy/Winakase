#include "dwindle.h"

#include <algorithm>

namespace winakase::wm {

Dwindle::Node* Dwindle::find(Node* node, HWND hwnd) {
  if (!node) return nullptr;
  if (node->hwnd) return node->hwnd == hwnd ? node : nullptr;
  if (Node* n = find(node->a.get(), hwnd)) return n;
  return find(node->b.get(), hwnd);
}

Dwindle::Node* Dwindle::find(HWND hwnd) const { return find(mRoot.get(), hwnd); }

void Dwindle::collect(const Node* node, QList<HWND>& out) {
  if (!node) return;
  if (node->hwnd) {
    out << node->hwnd;
    return;
  }
  collect(node->a.get(), out);
  collect(node->b.get(), out);
}

QList<HWND> Dwindle::windows() const {
  QList<HWND> out;
  collect(mRoot.get(), out);
  return out;
}

void Dwindle::insert(HWND hwnd, HWND target, const QRect& area, int gap) {
  if (!hwnd || contains(hwnd)) return;
  auto leaf = std::make_unique<Node>();
  leaf->hwnd = hwnd;
  if (!mRoot) {
    mRoot = std::move(leaf);
    mLastInserted = hwnd;
    return;
  }
  Node* at = find(target);
  if (!at) at = find(mLastInserted);
  if (!at) {
    // Fall back to the deepest right-hand leaf: where dwindle's spiral ends.
    at = mRoot.get();
    while (!at->hwnd) at = at->b.get();
  }
  layout(area, gap); // refresh each node's rect to choose the split direction

  // The leaf becomes a split holding the old window (first) and the new one (second).
  auto old = std::make_unique<Node>();
  old->hwnd = at->hwnd;
  at->hwnd = nullptr;
  at->sideBySide = at->rect.width() >= at->rect.height();
  at->ratio = 0.5;
  old->parent = at;
  leaf->parent = at;
  at->a = std::move(old);
  at->b = std::move(leaf);
  mLastInserted = hwnd;
}

void Dwindle::remove(HWND hwnd) {
  Node* node = find(hwnd);
  if (!node) return;
  if (mLastInserted == hwnd) mLastInserted = nullptr;
  Node* parent = node->parent;
  if (!parent) {
    mRoot.reset();
    return;
  }
  // The sibling takes the parent's place.
  std::unique_ptr<Node> sibling = std::move(parent->a.get() == node ? parent->b : parent->a);
  Node* grand = parent->parent;
  sibling->parent = grand;
  if (!grand) {
    mRoot = std::move(sibling);
  } else if (grand->a.get() == parent) {
    grand->a = std::move(sibling);
  } else {
    grand->b = std::move(sibling);
  }
}

void Dwindle::swap(HWND a, HWND b) {
  Node* na = find(a);
  Node* nb = find(b);
  if (!na || !nb || na == nb) return;
  std::swap(na->hwnd, nb->hwnd);
}

void Dwindle::replace(HWND old, HWND now) {
  if (Node* n = find(old)) n->hwnd = now;
  if (mLastInserted == old) mLastInserted = now;
}

void Dwindle::toggleSplit(HWND hwnd) {
  Node* node = find(hwnd);
  if (node && node->parent) node->parent->sideBySide = !node->parent->sideBySide;
}

void Dwindle::resize(HWND hwnd, int dx, int dy, const QRect& area, int gap) {
  Node* node = find(hwnd);
  if (!node) return;
  layout(area, gap);
  auto adjust = [node](bool horizontal, int delta) {
    if (!delta) return;
    // The nearest split of this orientation above the window moves its shared edge.
    for (Node* child = node, *p = node->parent; p; child = p, p = p->parent) {
      if (p->sideBySide != horizontal) continue;
      const int span = horizontal ? p->rect.width() : p->rect.height();
      if (span <= 0) return;
      const double step = double(delta) / span;
      p->ratio = std::clamp(p->ratio + (p->a.get() == child ? step : -step), 0.1, 0.9);
      return;
    }
  };
  adjust(true, dx);
  adjust(false, dy);
}

bool Dwindle::moveEdges(HWND hwnd, int dx, int dy, bool right, bool bottom, const QRect& area, int gap) {
  Node* node = find(hwnd);
  if (!node) return false;
  layout(area, gap);
  auto adjust = [node](bool horizontal, bool firstHalf, int delta) -> bool {
    if (!delta) return true;
    // The split whose shared edge is that side of the window: the window is in its
    // first half for the right / bottom edge, in its second for the left / top one.
    for (Node* child = node, *p = node->parent; p; child = p, p = p->parent) {
      if (p->sideBySide != horizontal || (p->a.get() == child) != firstHalf) continue;
      const int span = horizontal ? p->rect.width() : p->rect.height();
      if (span > 0) p->ratio = std::clamp(p->ratio + double(delta) / span, 0.1, 0.9);
      return true;
    }
    return false;
  };
  const bool x = adjust(true, right, dx);
  const bool y = adjust(false, bottom, dy);
  return x && y;
}

QSize Dwindle::minimum(const Node* node, int gap) {
  if (!node) return {};
  if (node->hwnd) return minSizeOf ? minSizeOf(node->hwnd).expandedTo(QSize(0, 0)) : QSize(0, 0);
  const QSize a = minimum(node->a.get(), gap), b = minimum(node->b.get(), gap);
  return node->sideBySide ? QSize(a.width() + gap + b.width(), qMax(a.height(), b.height()))
                          : QSize(qMax(a.width(), b.width()), a.height() + gap + b.height());
}

QSize Dwindle::minimum(int gap) const { return minimum(mRoot.get(), gap); }

namespace {
// The first side's length: the ratio's share, moved as needed so both sides get their
// minimum; when both can't, shared in proportion to the minimums.
int splitLength(int avail, double ratio, int minA, int minB) {
  int len = int(avail * ratio);
  if (minA + minB <= avail) return std::clamp(len, minA, avail - minB);
  return minA + minB > 0 ? int(double(avail) * minA / (minA + minB)) : len;
}
} // namespace

void Dwindle::place(const Node* node, const QRect& rect, int gap, QList<QPair<HWND, QRect>>& out, bool reorient) {
  node->rect = rect;
  if (node->hwnd) {
    out << qMakePair(node->hwnd, rect);
    return;
  }
  const QSize minA = minimum(node->a.get(), gap), minB = minimum(node->b.get(), gap);
  // Side by side where the two can't fit next to each other but fit one over the other
  // (or the other way round): turn the split for this layout, the tree keeps its own.
  // Under a turned split the tiles have other shapes: split them by shape, as dwindle
  // does when it makes a split.
  bool sideBySide = reorient ? rect.width() > rect.height() : node->sideBySide;
  const bool fitsSide = minA.width() + gap + minB.width() <= rect.width() && qMax(minA.height(), minB.height()) <= rect.height();
  const bool fitsStack = minA.height() + gap + minB.height() <= rect.height() && qMax(minA.width(), minB.width()) <= rect.width();
  if (sideBySide && !fitsSide && fitsStack) sideBySide = false;
  else if (!sideBySide && !fitsStack && fitsSide) sideBySide = true;
  QRect first = rect, second = rect;
  if (sideBySide) {
    const int w = splitLength(rect.width() - gap, node->ratio, minA.width(), minB.width());
    first.setWidth(w);
    second.setLeft(rect.left() + w + gap);
  } else {
    const int h = splitLength(rect.height() - gap, node->ratio, minA.height(), minB.height());
    first.setHeight(h);
    second.setTop(rect.top() + h + gap);
  }
  const bool turned = reorient || sideBySide != node->sideBySide;
  place(node->a.get(), first, gap, out, turned);
  place(node->b.get(), second, gap, out, turned);
}

QList<QPair<HWND, QRect>> Dwindle::layout(const QRect& area, int gap) const {
  QList<QPair<HWND, QRect>> out;
  if (mRoot) place(mRoot.get(), area, gap, out);
  return out;
}

} // namespace winakase::wm
