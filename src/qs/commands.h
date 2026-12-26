#pragma once

// Command bridge: how the Linux commands Omarchy's QML runs are answered on Windows.
//
//  1. Builtins answered in-process (hyprctl, against winakase-wm).
//  2. Windows implementations in <project>/windows/bin/<name>.ps1, with the same
//     arguments and output contract as Omarchy's bin/<name>.
//  3. Omarchy's own script, where windows/commands.txt says it runs as it is, through
//     winakase.exe: the same as from a terminal.
//  4. The small bash scripts in the shell's QML (bash -c "..."), in Git's bash. What they
//     call that Windows lacks isn't found, as on a Linux without it.
//  5. Anything else is recorded and fails like a missing command (exit 127).

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>

class QObject;

namespace winakase::qs {

struct BuiltinResult {
  int exitCode = 0;
  QByteArray out;
  QByteArray err;
};

void setCommandRoot(const QString& windowsBinDir, const QString& commandDir);

// Strips the wrappers Omarchy puts around commands for Linux children
// (`env -u ... cmd`, `bash -lc 'exec "$@"' bash cmd`) down to the command itself.
QStringList unwrapCommand(const QStringList& command);

bool runBuiltin(const QStringList& command, BuiltinResult& result);

// omarchy-shell <target> <method> [args...]: Omarchy's IPC into the running shell, which
// its own socket answers through IpcRegistry.call. Set once the shell has loaded.
// Returns false when nothing ran (no such target or method).
using IpcCall = std::function<bool(const QString& target, const QString& method, const QStringList& args, QString* output)>;
void setIpcCall(IpcCall call);
// Quickshell.execDetached / Process.startDetached: builtin, Windows script, or recorded.
void launchDetached(const QStringList& command, bool any = false);
// `any`: a program Winakase knows nothing of runs too, in Git's bash (plugins.h).
bool resolveAny(const QStringList& command, QString& program, QStringList& args);
// Without the login shells, uwsm-app and the like around it.
QStringList unwrapCommand(const QStringList& command);

bool resolveScript(const QStringList& command, QString& program, QStringList& args);

// Whether the command has an answer here: in-process, a Windows script or Omarchy's own.
bool canRun(const QStringList& command);

// Keeps the shell's PATH, and so that of all it starts, up with what gets installed.
void followAccountPath(QObject* parent);

// Omarchy's { launch = "<app>", focus = "<pattern>" }: to its window, or started.
QStringList launchLine(const QString& app, const QString& focus);
// A key's command, or the offer to install the program it needs when that isn't here.
QStringList orOffer(const QStringList& command);
bool knownOffer(const QString& word);

// The names in Apps & features.
QStringList installedPrograms();

} // namespace winakase::qs
