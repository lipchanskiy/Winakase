#pragma once

// The notebook's own touchpad and touch screen, for the menu and `winakase --own`.

#include <windows.h>

#include <string_view>

namespace winakase {

// SPI_GETTOUCHPADPARAMETERS and its structure, version 1: Windows 11 24H2 and later.
struct Touchpad {
  UINT version = 1, contacts = 0, legacy = 0;
  UINT present : 1 = 0, legacyPresent : 1 = 0, mouse : 1 = 0, enabled : 1 = 0, active : 1 = 0, feedback : 1 = 0, clickForce : 1 = 0, : 25;
  UINT settings = 0, sensitivity = 0, speed = 0, feedbackIntensity = 0, clickSensitivity = 0, zoneWidth = 0, zoneHeight = 0;
  bool read() { return SystemParametersInfoW(0x00AE, sizeof *this, this, 0); }
  bool write() { return SystemParametersInfoW(0x00AF, sizeof *this, this, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE); }
};
static_assert(sizeof(Touchpad) == 44);

inline bool hasTouchpad() {
  Touchpad pad;
  return pad.read() && (pad.present || pad.legacyPresent);
}
inline bool hasTouchscreen() {
  const int touch = GetSystemMetrics(SM_DIGITIZER);
  return touch & NID_READY && touch & NID_INTEGRATED_TOUCH;
}
// How strongly the touchpad answers a press, as Omarchy names it: 0 for no such name.
inline UINT hapticStrength(std::wstring_view name) { return name == L"low" ? 25 : name == L"mid" ? 50 : name == L"high" ? 100 : 0; }

} // namespace winakase
