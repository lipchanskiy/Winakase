#include "border.h"

namespace winakase::wm {
namespace {

constexpr wchar_t kClass[] = L"WinakaseActiveBorder";
COLORREF gColor = RGB(0x33, 0xcc, 0xff);

LRESULT CALLBACK stripProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    HBRUSH brush = CreateSolidBrush(gColor);
    FillRect(dc, &ps.rcPaint, brush);
    DeleteObject(brush);
    EndPaint(hwnd, &ps);
    return 0;
  }
  case WM_ERASEBKGND: return 1;
  case WM_NCHITTEST: return HTTRANSPARENT;
  case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
  default: return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

} // namespace

ActiveBorder::ActiveBorder() {
  static bool registered = [] {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = stripProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    return RegisterClassExW(&wc) != 0;
  }();
  if (!registered) return;
  for (auto& strip : mStrips) {
    // Layered + transparent: clicks fall through to whatever is underneath.
    strip = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"winakase-border",
                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (strip) SetLayeredWindowAttributes(strip, 0, 255, LWA_ALPHA);
  }
}

ActiveBorder::~ActiveBorder() {
  for (auto strip : mStrips) {
    if (strip) DestroyWindow(strip);
  }
}

void ActiveBorder::setColor(COLORREF color) {
  gColor = color;
  for (auto strip : mStrips) {
    if (strip) InvalidateRect(strip, nullptr, FALSE);
  }
}

void ActiveBorder::show(HWND target, const QRect& r, int t) {
  if (!target || r.isEmpty()) {
    hide();
    return;
  }
  // Outside the window's visible bounds, in the gap Omarchy leaves around it.
  const QRect rects[4] = {
      QRect(r.left() - t, r.top() - t, r.width() + 2 * t, t),    // top
      QRect(r.left() - t, r.bottom() + 1, r.width() + 2 * t, t), // bottom
      QRect(r.left() - t, r.top(), t, r.height()),               // left
      QRect(r.right() + 1, r.top(), t, r.height()),              // right
  };
  // Right above the target in the z-order: windows over it stay over its frame too.
  HWND above = GetWindow(target, GW_HWNDPREV);
  for (HWND strip : mStrips) {
    if (above == strip) above = GetWindow(above, GW_HWNDPREV);
  }
  HWND insertAfter = above ? above : HWND_TOP;
  if (GetWindowLongPtrW(target, GWL_EXSTYLE) & WS_EX_TOPMOST) insertAfter = HWND_TOPMOST;
  HDWP batch = BeginDeferWindowPos(4);
  for (int i = 0; i < 4 && batch; i++) {
    if (!mStrips[i]) continue;
    batch = DeferWindowPos(batch, mStrips[i], insertAfter, rects[i].x(), rects[i].y(), rects[i].width(), rects[i].height(),
                           SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
  }
  if (batch) EndDeferWindowPos(batch);
  mShown = true;
}

void ActiveBorder::hide() {
  if (!mShown) return;
  for (auto strip : mStrips) {
    if (strip) ShowWindow(strip, SW_HIDE);
  }
  mShown = false;
}

} // namespace winakase::wm
