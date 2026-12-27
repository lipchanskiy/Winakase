#pragma once

// What Omarchy's own menu rows ask in their conditions, answered without starting bash:
// the menu asks a hundred of them each time it opens.

#include <QString>
#include <QStringList>

namespace winakase::qs::menustate {

// A command that answers by its exit code ("omarchy-toggle-enabled bar-off"): 1, 0, or -1
// for one not known here.
int test(const QStringList& words);

// A command that prints a setting ("omarchy-dock position"). False: not known here.
bool value(const QStringList& words, QString* out);

// [[ "$(command)" == "text" ]], with != too. 1, 0, or -1.
int comparison(const QString& term);

// Setup > Keyboard > Qconsole: what the empty console starts, "agent" or "terminal".
QString consoleStarts();

} // namespace winakase::qs::menustate
