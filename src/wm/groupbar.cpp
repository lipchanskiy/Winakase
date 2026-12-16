#include "groupbar.h"

#include <QTimer>
#include <QtGlobal>

namespace winakase::wm {
namespace {

constexpr wchar_t kClass[] = L"WinakaseGroupBar";

COLORREF mix(COLORREF a, COLORREF b, double t) {
  auto ch = [t](int x, int y) { return int(x + (y - x) * t + 0.5); };
  return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
}

void registerClass() {
  static bool done = false;
  if (done) return;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpszClassName = kClass;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
  wc.lpfnWndProc = DefWindowProcW; // replaced per window
  RegisterClassExW(&wc);
  done = true;
}

} // namespace

GroupBar::GroupBar(std::function<void(int)> onClick) : mOnClick(std::move(onClick)) {
  registerClass();
  mHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                          GetModuleHandleW(nullptr), nullptr);
  if (!mHwnd) return;
  SetWindowLongPtrW(mHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  SetWindowLongPtrW(mHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&GroupBar::proc));
}

GroupBar::~GroupBar() {
  if (mHwnd) {
    SetWindowLongPtrW(mHwnd, GWLP_USERDATA, 0);
    DestroyWindow(mHwnd);
  }
}

void GroupBar::show(const QRect& rect, const QStringList& titles, int active, const Look& look) {
  if (!mHwnd || rect.isEmpty()) return;
  mTitles = titles;
  mActive = active;
  mLook = look;
  // Right above the tiles (not topmost): floating windows and popups still cover it.
  SetWindowPos(mHwnd, HWND_TOP, rect.x(), rect.y(), rect.width(), rect.height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(mHwnd, nullptr, FALSE);
  mShown = true;
}

void GroupBar::hide() {
  if (!mHwnd || !mShown) return;
  ShowWindow(mHwnd, SW_HIDE);
  mShown = false;
}

int GroupBar::tabAt(int x) const {
  RECT client{};
  GetClientRect(mHwnd, &client);
  if (mTitles.isEmpty() || client.right <= 0) return -1;
  return qBound(0, int(qint64(x) * mTitles.size() / client.right), int(mTitles.size()) - 1);
}

void GroupBar::paint(HDC dc, const RECT& client) const {
  // Omarchy: tabs a little darker than the background, the active one lighter, with a
  // thin indicator in the accent colour under it; 5 px between tabs.
  HBRUSH back = CreateSolidBrush(mLook.background);
  FillRect(dc, &client, back);
  DeleteObject(back);
  const int n = qMax(1, int(mTitles.size()));
  const int gap = qMax(2, client.bottom / 5);
  const int indicator = qMax(1, client.bottom / 11);
  HFONT font = CreateFontW(-mLook.fontPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"JetBrainsMono Nerd Font");
  HFONT bold = CreateFontW(-mLook.fontPx, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"JetBrainsMono Nerd Font");
  SetBkMode(dc, TRANSPARENT);
  for (int i = 0; i < mTitles.size(); i++) {
    const bool on = i == mActive;
    RECT tab{client.right * i / n + (i ? gap / 2 : 0), 0, client.right * (i + 1) / n - (i < n - 1 ? gap / 2 : 0), client.bottom};
    HBRUSH fill = CreateSolidBrush(on ? mix(mLook.background, mLook.accent, 0.22) : mix(mLook.background, RGB(0, 0, 0), 0.18));
    FillRect(dc, &tab, fill);
    DeleteObject(fill);
    RECT line{tab.left, tab.bottom - indicator, tab.right, tab.bottom};
    HBRUSH mark = CreateSolidBrush(on ? mLook.accent : mix(mLook.background, mLook.foreground, 0.25));
    FillRect(dc, &line, mark);
    DeleteObject(mark);
    SelectObject(dc, on ? bold : font);
    SetTextColor(dc, on ? mLook.foreground : mix(mLook.background, mLook.foreground, 0.56));
    RECT text{tab.left + gap, 0, tab.right - gap, tab.bottom - indicator};
    const std::wstring title = mTitles[i].toStdWString();
    DrawTextW(dc, title.c_str(), int(title.size()), &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  DeleteObject(font);
  DeleteObject(bold);
}

LRESULT CALLBACK GroupBar::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto* self = reinterpret_cast<GroupBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  switch (msg) {
  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;
  case WM_ERASEBKGND:
    return 1;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    if (self) {
      RECT client{};
      GetClientRect(hwnd, &client);
      // Double-buffered: no flicker while titles change.
      HDC mem = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, client.right, client.bottom);
      HGDIOBJ old = SelectObject(mem, bmp);
      self->paint(mem, client);
      BitBlt(dc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, old);
      DeleteObject(bmp);
      DeleteDC(mem);
    }
    EndPaint(hwnd, &ps);
    return 0;
  }
  case WM_LBUTTONUP:
    if (self && self->mOnClick) {
      const int index = self->tabAt(short(LOWORD(lp)));
      auto click = self->mOnClick;
      // Not from inside the window procedure: the click may destroy this bar.
      if (index >= 0) QTimer::singleShot(0, [click, index] { click(index); });
    }
    return 0;
  default:
    break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace winakase::wm
