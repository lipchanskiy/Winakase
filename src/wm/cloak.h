#pragma once

// Hiding a window the way Windows hides those of other virtual desktops: the shell
// cloaks it (IApplicationView::SetCloak, undocumented, as komorebi and GlazeWM use it).
// Unlike SW_HIDE the app is not told anything, so apps that react to being hidden
// (Docker Desktop closed its window) are left alone.

#include <windows.h>

namespace winakase::wm {

// True when the window ended up in the requested state (checked through DWM).
// False when the shell's interface is unavailable or the window has no view: then the
// caller falls back to SW_HIDE.
bool setCloaked(HWND hwnd, bool cloaked);

// While setCloaked waits for Explorer's answer, COM lets other events in. A window that
// closes just then must not be dropped under the caller, who is still working with it.
bool cloaking();

} // namespace winakase::wm
