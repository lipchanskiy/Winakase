#pragma once

#include <QString>

namespace winakase::qs {

// Every battery that powers the machine, taken together.
struct Battery {
  enum State { Unknown, Charging, Discharging, Empty, FullyCharged, PendingCharge }; // UPowerDeviceState
  bool present = false, charging = false, discharging = false, online = false;
  double energy = 0, full = 0, design = 0; // Wh
  double rate = 0;                         // W, whichever way it flows
  int cycles = 0;
  int percent = 0;
  State state = Unknown;
  int seconds = 0; // to full or to empty; 0 when nobody can say
};
Battery readBattery();

// What omarchy-battery-status prints: a line to read, or with --shell the power panel's
// "name<tab>value" lines. Empty without a battery.
QString batteryStatus(bool forShell);

} // namespace winakase::qs
