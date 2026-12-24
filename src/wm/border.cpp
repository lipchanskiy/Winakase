#include "border.h"

#include <QRegularExpression>
#include <QtMath>

#include <cmath>

namespace winakase::wm {
namespace {

constexpr wchar_t kClass[] = L"WinakaseActiveBorder";

COLORREF native(const QColor& c) { return RGB(c.red(), c.green(), c.blue()); }

QColor mix(const QColor& a, const QColor& b, double t) {
  const auto part = [t](int from, int to) { return qRound(from + (to - from) * t); };
  return QColor(part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue()), part(a.alpha(), b.alpha()));
}

} // namespace

Gradient Gradient::parse(const QString& text) {
  Gradient g;
  static const QRegularExpression color(QStringLiteral(R"re(rgba?\(\s*([0-9a-fA-F]{6})([0-9a-fA-F]{2})?\s*\))re")), angle(QStringLiteral(R"re((-?\d+)deg)re"));
  for (auto it = color.globalMatch(text); it.hasNext();) {
    const auto m = it.next();
    QColor c(QLatin1Char('#') + m.captured(1));
    if (!m.captured(2).isEmpty()) c.setAlpha(m.captured(2).toInt(nullptr, 16));
    g.colors << c;
  }
  g.angle = angle.match(text).captured(1).toInt();
  return g;
}

QColor Gradient::at(double x, double y, const QRect& in) const {
  if (colors.isEmpty()) return Qt::transparent;
  if (colors.size() == 1 || in.isEmpty()) return colors[0];
  const double way = qDegreesToRadians(double(angle)), cx = std::cos(way), cy = std::sin(way);
  const double length = std::abs(in.width() * cx) + std::abs(in.height() * cy);
  const double t = qBound(0.0, ((x - in.x() - in.width() / 2.0) * cx + (y - in.y() - in.height() / 2.0) * cy) / length + 0.5, 1.0) * (colors.size() - 1);
  const int i = qMin(int(t), int(colors.size()) - 2);
  return mix(colors[i], colors[i + 1], t - i);
}

LRESULT CALLBACK Border::proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    if (const auto* strip = reinterpret_cast<const Strip*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
      RECT r{};
      GetClientRect(hwnd, &r);
      const auto vertex = [](LONG x, LONG y, COLORREF c) {
        return TRIVERTEX{x, y, COLOR16(GetRValue(c) << 8), COLOR16(GetGValue(c) << 8), COLOR16(GetBValue(c) << 8), 0};
      };
      TRIVERTEX ends[2] = {vertex(0, 0, strip->from), vertex(r.right, r.bottom, strip->to)};
      GRADIENT_RECT both{0, 1};
      GradientFill(dc, ends, 2, &both, 1, r.right >= r.bottom ? GRADIENT_FILL_RECT_H : GRADIENT_FILL_RECT_V);
    }
    EndPaint(hwnd, &ps);
    return 0;
  }
  case WM_ERASEBKGND: return 1;
  case WM_NCHITTEST: return HTTRANSPARENT;
  case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
  default: return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

Border::Border() {
  static const bool registered = [] {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    return RegisterClassExW(&wc) != 0;
  }();
  if (!registered) return;
  for (auto& strip : mStrips) {
    // Layered + transparent: clicks fall through to whatever is underneath.
    strip.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"winakase-border", WS_POPUP, 0, 0,
                                 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (strip.hwnd) SetWindowLongPtrW(strip.hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&strip));
  }
}

Border::~Border() {
  for (auto& strip : mStrips)
    if (strip.hwnd) DestroyWindow(strip.hwnd);
}

void Border::paint(const Gradient& active, const Gradient& inactive, double share) {
  mActive = active;
  mInactive = inactive;
  mShare = share;
  for (int i = 0; i < 4; i++) {
    Strip& s = mStrips[i];
    if (!s.hwnd) continue;
    const auto color = [&](const QPoint& p) { return mix(mInactive.at(p.x(), p.y(), mFrame), mActive.at(p.x(), p.y(), mFrame), mShare); };
    const QColor from = color(s.rect.topLeft()), to = color(i < 2 ? s.rect.topRight() : s.rect.bottomLeft());
    const int alpha = (from.alpha() + to.alpha()) / 2;
    if (alpha != s.alpha) SetLayeredWindowAttributes(s.hwnd, 0, BYTE(alpha), LWA_ALPHA);
    if (native(from) != s.from || native(to) != s.to) InvalidateRect(s.hwnd, nullptr, FALSE);
    s.from = native(from);
    s.to = native(to);
    s.alpha = alpha;
  }
}

void Border::show(HWND target, const QRect& r, int t) {
  const QSize before = mFrame.size();
  // Outside the window's visible bounds, in the gap Omarchy leaves around it.
  mFrame = r.adjusted(-t, -t, t, t);
  mStrips[0].rect = QRect(r.left() - t, r.top() - t, r.width() + 2 * t, t);    // top
  mStrips[1].rect = QRect(r.left() - t, r.bottom() + 1, r.width() + 2 * t, t); // bottom
  mStrips[2].rect = QRect(r.left() - t, r.top(), t, r.height());               // left
  mStrips[3].rect = QRect(r.right() + 1, r.top(), t, r.height());              // right
  // Right above the target in the z-order: windows over it stay over its frame too.
  HWND above = GetWindow(target, GW_HWNDPREV);
  const auto own = [this](HWND hwnd) { return hwnd && (hwnd == mStrips[0].hwnd || hwnd == mStrips[1].hwnd || hwnd == mStrips[2].hwnd || hwnd == mStrips[3].hwnd); };
  while (own(above)) above = GetWindow(above, GW_HWNDPREV);
  const bool topmost = GetWindowLongPtrW(target, GWL_EXSTYLE) & WS_EX_TOPMOST;
  if (topmost != mTopmost) {
    for (const auto& s : mStrips)
      if (s.hwnd) SetWindowPos(s.hwnd, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    mTopmost = topmost;
  }
  // Behind the last topmost window is the top of the others, for one that isn't.
  if (!topmost && above && (GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) above = nullptr;
  const HWND after = above ? above : topmost ? HWND_TOPMOST : HWND_TOP;
  HDWP batch = BeginDeferWindowPos(4);
  for (const auto& s : mStrips) {
    if (!s.hwnd || !batch) continue;
    batch = DeferWindowPos(batch, s.hwnd, after, s.rect.x(), s.rect.y(), s.rect.width(), s.rect.height(), SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
  }
  if (batch) EndDeferWindowPos(batch);
  if (before != mFrame.size()) {
    if (mShare >= 0) paint(Gradient(mActive), Gradient(mInactive), mShare);
    for (const auto& s : mStrips)
      if (s.hwnd) InvalidateRect(s.hwnd, nullptr, FALSE);
  }
}

} // namespace winakase::wm
