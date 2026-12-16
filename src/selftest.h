#pragma once

namespace winakase {
// Scripted WM check driven through Hyprland.dispatch(); logs PASS/FAIL lines and quits.
// Run with WINAKASE_WM_FILTER set so only a test window is managed.
void runSelfTest();
} // namespace winakase
