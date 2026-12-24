#pragma once

#include <QString>

namespace winakase {

// The folder of commands `winakase` runs: Omarchy's router and one file per command,
// each what windows/commands.txt says it is on Windows. Rebuilt when any source changed.
bool prepareCommands(const QString& omarchySource, const QString& target);

} // namespace winakase
