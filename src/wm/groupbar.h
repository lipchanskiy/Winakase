#pragma once

// Hyprland's groupbar over a group's tile (Omarchy's looknfeel: 22 px, monospace 12,
// the active tab marked): one tab per window of the group, a click switches to it.
// A click-through-free, never-activating window of our own, drawn with GDI like the
// active border.

#include <QRect>
#include <QStringList>

#include <functional>

#include <windows.h>

namespace winakase::wm {

class GroupBar {
public:
  explicit GroupBar(std::function<void(int index)> onClick);
  ~GroupBar();
  GroupBar(const GroupBar&) = delete;
  GroupBar& operator=(const GroupBar&) = delete;

  struct Look {
    COLORREF accent = RGB(0x33, 0xcc, 0xff);
    COLORREF background = RGB(0x2e, 0x34, 0x40);
    COLORREF foreground = RGB(0xd8, 0xde, 0xe9);
    int fontPx = 16;
  };
  // `rect` in physical pixels, above the group's window.
  void show(const QRect& rect, const QStringList& titles, int active, const Look& look);
  void hide();

private:
  static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  void paint(HDC dc, const RECT& client) const;
  int tabAt(int x) const;

  HWND mHwnd = nullptr;
  std::function<void(int)> mOnClick;
  QStringList mTitles;
  int mActive = 0;
  Look mLook;
  bool mShown = false;
};

} // namespace winakase::wm
