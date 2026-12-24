#pragma once

namespace winakase::wm {

// Hyprland's cursor.zoom_factor: the whole screen enlarged round the pointer, by Windows'
// Magnifier interface. 1 is off. Windows ends it with the process.
void zoomBy(double add);
void zoomReset();

bool magnifier(); // Windows' interface for it, made ready

} // namespace winakase::wm
