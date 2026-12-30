#pragma once

#include <QString>
#include <QStringList>

namespace winakase::qs {

// The current theme carried over to Windows itself and to apps: "windows" (light or dark,
// and the accent), "terminal" (Windows Terminal), "vscode" (VS Code and its relatives), "zed",
// "obsidian". "claude", "herdr-app", "pi" and "t3code" get a theme to choose in the app, from
// Omarchy's own scripts, which look at the same flags.
// How each looked before is kept in theme-apps.json, and comes back when it is left out.
namespace themeapps {

QStringList names();
bool included(const QString& app);
bool apply(const QString& app, QString& error);                 // does nothing for one left out
bool terminalFont(const QString& family, QString& error);         // Windows Terminal's, unless it is left out
bool include(const QString& app, bool on, QString& error);

QStringList restoreAll(); // every look from before, for good; what went wrong

} // namespace themeapps
} // namespace winakase::qs
