#include "log.h"

#include <QDate>
#include <QDateTime>
#include <QFile>
#include <QMap>
#include <QMutex>
#include <QTextStream>

#include <cstdio>

namespace winakase {
namespace {

QFile* gLogFile = nullptr;
QString gLogPath;
qint64 gLogBytes = 0;
QDate gLogDate;
QMutex gMutex;

// A shell can run for weeks: past this a log starts over, the old one kept as .1.
constexpr qint64 kLogLimit = 10 * 1024 * 1024;

// path -> path.1 -> ... -> path.5: the last runs (or the last 10 MB pieces of a long one).
void shiftLogs(const QString& path) {
  for (int i = 5; i >= 1; i--) {
    const QString from = i == 1 ? path : QStringLiteral("%1.%2").arg(path).arg(i - 1);
    const QString to = QStringLiteral("%1.%2").arg(path).arg(i);
    QFile::remove(to);
    QFile::rename(from, to);
  }
}

void openLog() {
  gLogFile = new QFile(gLogPath);
  if (!gLogFile->open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    std::fprintf(stderr, "cannot open log %s\n", qPrintable(gLogPath));
  gLogBytes = 0;
  gLogDate = QDate(); // the next line says the date
}

void writeLogLine(const QByteArray& line) {
  if (!gLogFile) return;
  if (gLogBytes > kLogLimit) {
    gLogFile->write("log continues in a new file\n");
    delete gLogFile;
    shiftLogs(gLogPath);
    openLog();
  }
  // Lines carry the time of day only: a date line at the start and when the day changes.
  const QDate today = QDate::currentDate();
  if (today != gLogDate) {
    gLogDate = today;
    const QByteArray stamp = "--- " + today.toString(Qt::ISODate).toUtf8() + " ---\n";
    gLogFile->write(stamp);
    gLogBytes += stamp.size();
  }
  gLogFile->write(line);
  gLogBytes += line.size();
  gLogFile->flush();
}

struct CommandStat {
  QString mode;
  int count = 0;
  QString example;
};
QMap<QString, CommandStat> gCommands;

void handler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
  // Windows gives a process only a few high-resolution timers; past them Qt falls back
  // to normal ones (fine for animations) and says so for every timer. Once is enough.
  if (msg.startsWith(QLatin1String("QEventDispatcherWin32Private::registerTimer: Failed to create a precise timer"))) {
    static bool said = false;
    if (said) return;
    said = true;
    handler(QtInfoMsg, ctx, QStringLiteral("Qt: out of high-resolution timers, the rest use normal ones (shown once)"));
    return;
  }
  static const char* kinds[] = {"debug", "warning", "critical", "fatal", "info"};
  QString line = QStringLiteral("%1 [%2] %3")
                     .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                          QString::fromLatin1(kinds[type]), msg);
  if (ctx.file && type != QtDebugMsg && type != QtInfoMsg) {
    line += QStringLiteral("  (%1:%2)").arg(QString::fromUtf8(ctx.file)).arg(ctx.line);
  }
  QMutexLocker lock(&gMutex);
  writeLogLine(line.toUtf8() + '\n');
  std::fprintf(stderr, "%s\n", line.toLocal8Bit().constData());
}

// "omarchy-foo --bar x" and "omarchy-foo --bar y" are the same command for the report.
QString commandKey(const QStringList& command) {
  if (command.isEmpty()) return QStringLiteral("<empty>");
  QString program = command.first().section(QLatin1Char('/'), -1);
  if ((program == QLatin1String("bash") || program == QLatin1String("sh")) && command.size() >= 3
      && command.at(1) == QLatin1String("-c")) {
    QString script = command.at(2).simplified();
    return program + QStringLiteral(" -c ") + script.left(60);
  }
  return program;
}

} // namespace

void installLog(const QString& path) {
  // Keep the last runs, so a short test run never overwrites the log of a session that
  // showed a problem.
  gLogPath = path;
  shiftLogs(path);
  openLog();
  qInstallMessageHandler(handler);
}

void recordCommand(const QString& mode, const QStringList& command, int exitCode) {
  Q_UNUSED(exitCode);
  QMutexLocker lock(&gMutex);
  auto& stat = gCommands[commandKey(command)];
  stat.mode = mode;
  stat.count++;
  if (stat.example.isEmpty()) stat.example = command.join(QLatin1Char(' ')).left(300);
}

void writeCommandReport(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return;
  QTextStream out(&file);
  QMutexLocker lock(&gMutex);
  out << "mode\tcount\tcommand\texample\n";
  for (auto it = gCommands.cbegin(); it != gCommands.cend(); ++it) {
    out << it->mode << '\t' << it->count << '\t' << it.key() << '\t' << it->example << '\n';
  }
}

} // namespace winakase
