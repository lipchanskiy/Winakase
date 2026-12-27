#include "unpacking.h"

#include <windows.h>

#include <dwmapi.h>

#include <future>

namespace winakase {
namespace {

LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
  if (message == WM_CLOSE) return 0; // goes by itself
  if (message != WM_PAINT) return DefWindowProcW(window, message, w, l);
  PAINTSTRUCT paint;
  HDC dc = BeginPaint(window, &paint);
  RECT area;
  GetClientRect(window, &area);
  const int dpi = int(GetDpiForWindow(window));
  HBRUSH back = CreateSolidBrush(RGB(0x1a, 0x1b, 0x26));
  FillRect(dc, &area, back);
  DeleteObject(back);
  SetBkMode(dc, TRANSPARENT);
  const auto line = [&](const wchar_t* text, int size, int weight, COLORREF color, int top) {
    HFONT font = CreateFontW(-MulDiv(size, dpi, 96), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    RECT place{area.left, MulDiv(top, dpi, 96), area.right, area.bottom};
    DrawTextW(dc, text, -1, &place, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(font);
  };
  line(L"Winakase is getting ready", 20, FW_SEMIBOLD, RGB(0xc0, 0xca, 0xf5), 32);
  line(L"Only this first time after an installation or an update.", 14, FW_NORMAL, RGB(0x9a, 0xa5, 0xce), 70);
  EndPaint(window, &paint);
  return 0;
}

} // namespace

UnpackingNotice::UnpackingNotice() {
  std::promise<void> ready;
  auto shown = ready.get_future();
  thread_ = std::thread([this, &ready] {
    id_ = GetCurrentThreadId();
    WNDCLASSW kind{};
    kind.lpfnWndProc = procedure;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.hCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
    kind.lpszClassName = L"WinakaseUnpacking";
    RegisterClassW(&kind);
    const int dpi = int(GetDpiForSystem()), width = MulDiv(440, dpi, 96), height = MulDiv(130, dpi, 96);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, kind.lpszClassName, L"Winakase", WS_POPUP, (GetSystemMetrics(SM_CXSCREEN) - width) / 2,
                                  (GetSystemMetrics(SM_CYSCREEN) - height) / 2, width, height, nullptr, nullptr, kind.hInstance, nullptr);
    if (window) {
      const DWORD round = 2; // DWMWCP_ROUND
      DwmSetWindowAttribute(window, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
      ShowWindow(window, SW_SHOWNOACTIVATE);
    }
    MSG message;
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE); // the queue is there for the destructor's message
    ready.set_value();
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    if (window) DestroyWindow(window);
  });
  shown.wait();
}

UnpackingNotice::~UnpackingNotice() {
  PostThreadMessageW(id_, WM_QUIT, 0, 0);
  thread_.join();
}

} // namespace winakase
