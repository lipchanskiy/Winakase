#pragma once

// systemd's one-off user timers, which Omarchy's reminders are made of (systemd-run
// --on-active, systemctl --user list-timers / stop; the commands themselves are in
// windows/tools-bin). They outlive the shell: one that came due meanwhile runs at its start.

#include <QByteArray>
#include <QStringList>

namespace winakase::qs::timers {

// Call once commands can be run.
void start(const QString& file);
// winakase-timer add <unit> <seconds> <command...> | list <glob> [json] | stop <unit...>
bool run(const QStringList& args, QByteArray& out);

} // namespace winakase::qs::timers
