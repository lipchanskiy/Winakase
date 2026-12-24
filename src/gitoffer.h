#pragma once

namespace winakase {

// Without Git for Windows the desktop runs but Omarchy's commands don't: asks once
// whether to install it. Returns at once; the question is a window of its own.
void offerGit();
// Omarchy's wallpapers, the same way. Not before Git is there, which themes need.
void offerWallpapers();

} // namespace winakase
