#include "awake.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>

#include <windows.h>

namespace winakase::qs {

void followStayAwake(const QString& dir) {
  QDir().mkpath(dir);
  const auto apply = [file = dir + QStringLiteral("/stay-awake")] {
    static bool now = false;
    const bool awake = QFileInfo::exists(file);
    if (awake == now) return;
    now = awake;
    SetThreadExecutionState(ES_CONTINUOUS | (awake ? ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : 0));
    qInfo("idle: %s", awake ? "Windows is kept awake" : "Windows may sleep and lock again");
  };
  auto* watcher = new QFileSystemWatcher({dir}, qApp);
  QObject::connect(watcher, &QFileSystemWatcher::directoryChanged, qApp, apply);
  apply();
}

} // namespace winakase::qs
