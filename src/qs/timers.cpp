#include "timers.h"

#include "commands.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>

namespace winakase::qs::timers {
namespace {

struct Entry {
  QString unit;
  qint64 due = 0; // ms since the epoch: the clock's time, also after a sleep
  QStringList command;
};

QString gFile;
QList<Entry> gEntries; // soonest first
QTimer* gTimer = nullptr;

void save() {
  QJsonArray all;
  for (const Entry& e : std::as_const(gEntries))
    all << QJsonObject{{QStringLiteral("unit"), e.unit}, {QStringLiteral("due"), e.due}, {QStringLiteral("command"), QJsonArray::fromStringList(e.command)}};
  QDir().mkpath(QFileInfo(gFile).path());
  QSaveFile file(gFile);
  if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(all).toJson()) < 0 || !file.commit())
    qWarning("timers: cannot write %s", qPrintable(gFile));
}

void next() {
  if (gEntries.isEmpty()) return gTimer->stop();
  // Not in one go: a timer stands still while the computer sleeps.
  gTimer->start(int(qBound(qint64(0), gEntries.first().due - QDateTime::currentMSecsSinceEpoch(), qint64(15000))));
}

void fire() {
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  QList<Entry> due;
  while (!gEntries.isEmpty() && gEntries.first().due <= now) due << gEntries.takeFirst();
  if (!due.isEmpty()) save();
  for (const Entry& e : std::as_const(due)) {
    qInfo("timers: %s is due", qPrintable(e.unit));
    launchDetached(e.command);
  }
  next();
}

void add(const Entry& entry) {
  gEntries.insert(std::upper_bound(gEntries.begin(), gEntries.end(), entry, [](const Entry& a, const Entry& b) { return a.due < b.due; }), entry);
}

} // namespace

void start(const QString& file) {
  gFile = file;
  gTimer = new QTimer(qApp);
  gTimer->setSingleShot(true);
  QObject::connect(gTimer, &QTimer::timeout, qApp, fire);
  QFile f(file);
  if (f.open(QIODevice::ReadOnly)) {
    for (const auto& value : QJsonDocument::fromJson(f.readAll()).array()) {
      Entry e{value[QStringLiteral("unit")].toString(), value[QStringLiteral("due")].toInteger(), {}};
      for (const auto& word : value[QStringLiteral("command")].toArray()) e.command << word.toString();
      if (!e.unit.isEmpty() && !e.command.isEmpty()) add(e);
    }
  }
  next();
}

bool run(const QStringList& args, QByteArray& out) {
  if (!gTimer) return false;
  const QString what = args.value(0);
  if (what == QLatin1String("add") && args.size() > 3) {
    bool ok = false;
    const double seconds = args[2].toDouble(&ok);
    if (!ok || seconds < 0 || seconds > 366 * 86400.0) return false;
    if (std::any_of(gEntries.cbegin(), gEntries.cend(), [&](const Entry& e) { return e.unit == args[1]; })) return false;
    add({args[1], QDateTime::currentMSecsSinceEpoch() + qint64(seconds * 1000), args.mid(3)});
  } else if (what == QLatin1String("list") && args.size() > 1) {
    const auto glob = QRegularExpression::fromWildcard(args[1], Qt::CaseSensitive);
    QJsonArray rows;
    for (const Entry& e : std::as_const(gEntries)) {
      const QString timer = e.unit + QStringLiteral(".timer"), service = e.unit + QStringLiteral(".service");
      if (!glob.match(timer).hasMatch()) continue;
      rows << QJsonObject{{QStringLiteral("next"), e.due * 1000}, {QStringLiteral("unit"), timer}, {QStringLiteral("activates"), service}};
      if (args.value(2) != QLatin1String("json"))
        out += QDateTime::fromMSecsSinceEpoch(e.due).toString(QStringLiteral("ddd yyyy-MM-dd HH:mm:ss ")).toUtf8() + timer.toUtf8() + ' ' + service.toUtf8() + '\n';
    }
    if (args.value(2) == QLatin1String("json")) out = QJsonDocument(rows).toJson(QJsonDocument::Compact) + '\n';
    return true;
  } else if (what == QLatin1String("stop") && args.size() > 1) {
    gEntries.removeIf([&](const Entry& e) {
      return args.contains(e.unit + QStringLiteral(".timer")) || args.contains(e.unit + QStringLiteral(".service")) || args.contains(e.unit);
    });
  } else {
    return false;
  }
  save();
  next();
  return true;
}

} // namespace winakase::qs::timers
