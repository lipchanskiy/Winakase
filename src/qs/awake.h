#pragma once

#include <QString>

namespace winakase::qs {

// Omarchy's "Stay Awake" (omarchy-toggle-idle): while its flag file is there, Windows
// neither sleeps nor turns the screen off or locks for want of input.
void followStayAwake(const QString& indicatorsDir);

} // namespace winakase::qs
