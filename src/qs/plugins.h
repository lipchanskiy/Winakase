#pragma once

// The user's plugins and what they may run. Omarchy's plugins are code inside the shell; one
// that wants to start programs asks once, and the answer is kept in
// ~/.config/winakase/plugins-allowed, a line for each plugin.

#include <QObject>
#include <QStringList>

namespace winakase::qs::plugins {

// The id of the user's plugin whose JavaScript is calling; empty for Omarchy's and Winakase's.
QString caller(QObject* object);

bool allowed(const QString& id);
bool allow(const QString& id, bool may);

// What becomes of a command: Winakase's own code runs what canRun() knows, a plugin the user
// has allowed runs any program, and one without permission only what asks and shows.
enum class Verdict { Known, Any, Stopped };
// Stopped also asks the user, with a notification, once in a session.
Verdict judge(QObject* object, const QStringList& command);

// Whether QML may write the file (FileView): a plugin without permission writes its own.
bool mayWrite(QObject* object, const QString& path);

// What `cat` says of the files in /proc and /sys that plugins read for a system monitor.
// Null: no such file here.
QByteArray linuxFile(const QString& path);

} // namespace winakase::qs::plugins
