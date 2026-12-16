#include "paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace winakase {
namespace {
Paths gPaths;
}

const Paths& initPaths(const QString& omarchy) {
  Paths p;
  p.version = QStringLiteral(WINAKASE_VERSION);
  const QString share = QCoreApplication::applicationDirPath() + QStringLiteral("/share/winakase");
  p.installed = QFileInfo::exists(share + QStringLiteral("/stubs"));
  if (p.installed) {
    p.resources = share;
    p.omarchy = share + QStringLiteral("/omarchy");
    // %LOCALAPPDATA%: machine-local, not roaming (the staged Omarchy is 35 MB).
    p.data = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + QStringLiteral("/Winakase");
    p.home = QDir::homePath();
  } else {
    p.resources = QStringLiteral(WINAKASE_SOURCE_DIR);
    p.omarchy = qEnvironmentVariable("WINAKASE_OMARCHY_SRC", p.resources + QStringLiteral("/vendor/omarchy"));
    p.data = p.resources + QStringLiteral("/.sandbox");
    p.home = p.data + QStringLiteral("/home");
  }
  if (!omarchy.isEmpty()) p.omarchy = omarchy;
  if (qEnvironmentVariableIsSet("WINAKASE_DATA")) p.data = qEnvironmentVariable("WINAKASE_DATA");
  if (qEnvironmentVariableIsSet("WINAKASE_HOME")) p.home = qEnvironmentVariable("WINAKASE_HOME");
  for (QString* path : {&p.resources, &p.omarchy, &p.data, &p.home}) *path = QDir::cleanPath(QDir::fromNativeSeparators(*path));
  gPaths = p;
  return gPaths;
}

const Paths& paths() { return gPaths; }

} // namespace winakase
