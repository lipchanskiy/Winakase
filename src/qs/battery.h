#pragma once

#include <QString>

namespace winakase::qs {

// What omarchy-battery-status prints: a line to read, or with --shell the power panel's
// "name<tab>value" lines. Empty without a battery.
QString batteryStatus(bool forShell);

} // namespace winakase::qs
