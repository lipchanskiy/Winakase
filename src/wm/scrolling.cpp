#include "scrolling.h"

#include <QtGlobal>

#include <algorithm>

namespace winakase::wm {

int Scrolling::columnOf(HWND hwnd) const {
  for (int i = 0; i < mColumns.size(); i++)
    if (mColumns[i].windows.contains(hwnd)) return i;
  return -1;
}

QList<HWND> Scrolling::windows() const {
  QList<HWND> out;
  for (const auto& c : mColumns) out += c.windows;
  return out;
}

int Scrolling::columnWidth(int i, const QRect& area) const {
  const Column& c = mColumns[i];
  int width = qRound(c.width * area.width());
  // Windows apps don't shrink below their minimum: the column is as wide as its widest.
  if (minSizeOf)
    for (HWND hwnd : c.windows) width = qMax(width, minSizeOf(hwnd).width());
  return qMin(width, area.width());
}

int Scrolling::columnLeft(int i, const QRect& area, int gap) const {
  int x = 0;
  for (int k = 0; k < i; k++) x += columnWidth(k, area) + gap;
  return x;
}

int Scrolling::stripWidth(const QRect& area, int gap) const {
  if (mColumns.isEmpty()) return 0;
  return columnLeft(int(mColumns.size()) - 1, area, gap) + columnWidth(int(mColumns.size()) - 1, area);
}

void Scrolling::clampOffset(const QRect& area, int gap) {
  // No empty space past the last column while there's more strip to show.
  mOffset = qBound(0, mOffset, qMax(0, stripWidth(area, gap) - area.width()));
}

void Scrolling::insert(HWND hwnd, HWND target, const QRect& area, int gap) {
  if (contains(hwnd)) return;
  int at = columnOf(target ? target : mLastInserted);
  Column c;
  c.windows << hwnd;
  c.weights << 1.0;
  c.width = mColumnWidth;
  if (at < 0) at = int(mColumns.size()) - 1;
  mColumns.insert(at + 1, c);
  mLastInserted = hwnd;
  reveal(hwnd, area, gap);
}

void Scrolling::remove(HWND hwnd) {
  const int i = columnOf(hwnd);
  if (i < 0) return;
  Column& c = mColumns[i];
  const int k = int(c.windows.indexOf(hwnd));
  c.windows.removeAt(k);
  c.weights.removeAt(k);
  if (c.windows.isEmpty()) mColumns.removeAt(i);
  if (mLastInserted == hwnd) mLastInserted = nullptr;
  // The offset is checked against the strip at the next reveal / layout.
}

void Scrolling::swap(HWND a, HWND b) {
  const int ca = columnOf(a), cb = columnOf(b);
  if (ca < 0 || cb < 0) return;
  const int ka = int(mColumns[ca].windows.indexOf(a)), kb = int(mColumns[cb].windows.indexOf(b));
  mColumns[ca].windows[ka] = b;
  mColumns[cb].windows[kb] = a;
}

void Scrolling::replace(HWND old, HWND now) {
  const int i = columnOf(old);
  if (i < 0) return;
  mColumns[i].windows[mColumns[i].windows.indexOf(old)] = now;
  if (mLastInserted == old) mLastInserted = now;
}

// Super+J: in a column, the window joins the column to its left (stacked); alone
// in its column, the column's last window becomes a column of its own again.
void Scrolling::toggleSplit(HWND hwnd) {
  const int i = columnOf(hwnd);
  if (i < 0) return;
  Column& c = mColumns[i];
  if (c.windows.size() > 1) {
    const int k = int(c.windows.indexOf(hwnd));
    c.windows.removeAt(k);
    c.weights.removeAt(k);
    Column alone;
    alone.windows << hwnd;
    alone.weights << 1.0;
    alone.width = c.width;
    mColumns.insert(i + 1, alone);
  } else if (i > 0) {
    Column& left = mColumns[i - 1];
    left.windows << hwnd;
    left.weights << 1.0;
    mColumns.removeAt(i);
  }
}

void Scrolling::resize(HWND hwnd, int dx, int dy, const QRect& area, int gap) {
  const int i = columnOf(hwnd);
  if (i < 0 || area.width() <= 0) return;
  Column& c = mColumns[i];
  if (dx) c.width = qBound(0.1, c.width + double(dx) / area.width(), 1.0);
  if (dy && c.windows.size() > 1 && area.height() > 0) {
    const int k = int(c.windows.indexOf(hwnd));
    double total = 0;
    for (double w : c.weights) total += w;
    // Its share grows by dy; the others give it up in proportion.
    const double share = c.weights[k] / total;
    const double grown = qBound(0.1, share + double(dy) / area.height(), 0.9);
    const double rest = (1.0 - grown) / (1.0 - share);
    for (int n = 0; n < c.weights.size(); n++) c.weights[n] = n == k ? grown : c.weights[n] / total * rest;
  }
  reveal(hwnd, area, gap);
}

bool Scrolling::moveEdges(HWND hwnd, int dx, int dy, bool right, bool bottom, const QRect& area, int gap) {
  const int i = columnOf(hwnd);
  if (i < 0) return false;
  // Every column has both side edges to drag; top and bottom only between windows.
  const int k = int(mColumns[i].windows.indexOf(hwnd));
  const bool hasVertical = bottom ? k < mColumns[i].windows.size() - 1 : k > 0;
  resize(hwnd, right ? dx : -dx, hasVertical ? (bottom ? dy : -dy) : 0, area, gap);
  return true;
}

QList<QPair<HWND, QRect>> Scrolling::layout(const QRect& area, int gap) const {
  QList<QPair<HWND, QRect>> out;
  // The view starts at the strip's left: windows fill the screen from the left.
  const int shift = -qBound(0, mOffset, qMax(0, stripWidth(area, gap) - area.width()));
  for (int i = 0; i < mColumns.size(); i++) {
    const Column& c = mColumns[i];
    const int x = area.left() + shift + columnLeft(i, area, gap);
    const int width = columnWidth(i, area);
    double total = 0;
    for (double w : c.weights) total += w;
    const int usable = area.height() - gap * int(c.windows.size() - 1);
    int y = area.top();
    for (int k = 0; k < c.windows.size(); k++) {
      const int height = k == c.windows.size() - 1 ? area.bottom() + 1 - y : qRound(usable * c.weights[k] / total);
      out.append({c.windows[k], QRect(x, y, width, height)});
      y += height + gap;
    }
  }
  return out;
}

// Left / right: the next column (the window at the same height in it); up / down:
// within the column. Off-screen columns count: that's how the view scrolls.
HWND Scrolling::neighbour(HWND from, QChar dir) const {
  const int i = columnOf(from);
  if (i < 0) return nullptr;
  const Column& c = mColumns[i];
  const int k = int(c.windows.indexOf(from));
  if (dir == QLatin1Char('u')) return k > 0 ? c.windows[k - 1] : nullptr;
  if (dir == QLatin1Char('d')) return k < c.windows.size() - 1 ? c.windows[k + 1] : nullptr;
  const int j = dir == QLatin1Char('l') ? i - 1 : dir == QLatin1Char('r') ? i + 1 : -1;
  if (j < 0 || j >= mColumns.size()) return nullptr;
  const Column& next = mColumns[j];
  // The same place down the column, by share of its height.
  const double at = (k + 0.5) / c.windows.size();
  return next.windows[qBound(0, int(at * next.windows.size()), int(next.windows.size()) - 1)];
}

// Scrolls as little as shows the window's column whole.
bool Scrolling::reveal(HWND hwnd, const QRect& area, int gap) {
  const int i = columnOf(hwnd);
  if (i < 0) return false;
  const int before = mOffset;
  const int left = columnLeft(i, area, gap), right = left + columnWidth(i, area);
  if (left < mOffset) mOffset = left;
  else if (right > mOffset + area.width()) mOffset = right - area.width();
  clampOffset(area, gap);
  return mOffset != before;
}

} // namespace winakase::wm
