#include "gitoffer.h"

#include "git_bash.h"
#include "paths.h"
#include "qs/commands.h"

#include <QCoreApplication>
#include <QFile>

#include <shellapi.h>

#include <thread>

namespace winakase {

void fetchWallpapers() { qs::launchDetached({QStringLiteral("winakase-wallpapers"), QStringLiteral("install"), QStringLiteral("--quiet")}); }

static void installGitNow(bool wallpapers) {
  if (git::install(true) && !git::findBash().empty()) {
    if (wallpapers) QMetaObject::invokeMethod(QCoreApplication::instance(), fetchWallpapers, Qt::QueuedConnection);
    return;
  }
  if (MessageBoxW(nullptr, L"Git couldn't be installed. Open its download page?", L"Winakase", MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND) == IDYES)
    ShellExecuteW(nullptr, L"open", git::kDownloadPage, nullptr, nullptr, SW_SHOWNORMAL);
}

void installGit(bool wallpapers) { std::thread([wallpapers] { installGitNow(wallpapers); }).detach(); }

void offerGit() {
  if (!git::findBash().empty()) return;
  const QString asked = paths().data + QStringLiteral("/run/git-asked");
  if (QFile::exists(asked)) {
    qInfo("git: not installed (asked before); commands that need bash won't run");
    return;
  }
  if (QFile f(asked); f.open(QIODevice::WriteOnly)) f.write("Winakase asked to install Git for Windows. Delete this file to be asked again.\n");
  qInfo("git: not installed; asking");
  std::thread([] {
    const int answer = MessageBoxW(nullptr,
                                   L"Winakase runs Omarchy's commands in the bash that comes with Git for Windows, and Git isn't installed.\n\n"
                                   L"Install it now? It is installed for you only, with winget.\n\n"
                                   L"Without it the desktop works, but some keys and menu items don't.",
                                   L"Winakase", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
    if (answer != IDYES) return;
    installGitNow(false);
  }).detach();
}

void offerWallpapers() {
  if (git::findBash().empty() || !qEnvironmentVariableIsEmpty("WINAKASE_INSTANCE")) return;
  const QString asked = paths().data + QStringLiteral("/run/wallpapers-asked");
  if (QFile::exists(asked) || QFile::exists(paths().data + QStringLiteral("/wallpapers/version"))) return;
  if (QFile f(asked); f.open(QIODevice::WriteOnly)) f.write("Winakase asked to download Omarchy's wallpapers. Delete this file to be asked again.\n");
  std::thread([] {
    const int answer = MessageBoxW(nullptr,
                                   L"Download Omarchy's wallpapers? Every theme gets its own.\n\n"
                                   L"About 80 MB, from Omarchy's repository on GitHub (omacom/omarchy-themes-backgrounds, MIT licence).\n\n"
                                   L"Without them themes have a plain one drawn in their colours. "
                                   L"You can get them later: Install > Style > Omarchy's Wallpapers.",
                                   L"Winakase", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
    if (answer != IDYES) return;
    QMetaObject::invokeMethod(QCoreApplication::instance(), fetchWallpapers, Qt::QueuedConnection);
  }).detach();
}

} // namespace winakase
