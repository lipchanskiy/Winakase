#pragma once

#include <QString>
#include <QStringList>

namespace winakase {

// Writes Qt/QML messages to <sandbox>/winakase.log and stderr.
void installLog(const QString& path);

// Records every external command the shell tries to run (for the porting report).
void recordCommand(const QString& mode, const QStringList& command, int exitCode = -1);
void writeCommandReport(const QString& path);

} // namespace winakase
