#pragma once

namespace winakase {

// Answers `winakase --in-shell <command...>` from the user's terminals and scripts: the
// commands the shell runs in-process (hyprctl, omarchy-shell, the menu's).
void startBridge();

} // namespace winakase
