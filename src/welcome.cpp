#include <windows.h>

#undef GetCurrentTime
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>

#include "welcome.h"

#include "git_bash.h"
#include "gitoffer.h"
#include "paths.h"
#include "qs/commands.h"
#include "qs/fonts.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include <thread>

namespace winakase {
namespace {

// Windows' own switch for the package's start at sign-in (Settings > Apps > Startup).
void setSignIn(bool on) {
  std::thread([on] {
    try {
      winrt::init_apartment();
      const auto task = winrt::Windows::ApplicationModel::StartupTask::GetAsync(L"WinakaseAtSignIn").get();
      if (on) task.RequestEnableAsync().get();
      else task.Disable();
    } catch (const winrt::hresult_error& e) {
      qWarning("welcome: the start at sign-in stays as it is (0x%08x)", unsigned(e.code()));
    }
  }).detach();
}

void write(const QString& path, const char* text) {
  QDir().mkpath(QFileInfo(path).path());
  if (QFile f(path); f.open(QIODevice::WriteOnly)) f.write(text);
}

} // namespace

bool welcome() {
  const QString run = paths().data + QStringLiteral("/run"), seen = run + QStringLiteral("/welcomed");
  const QString picture = qEnvironmentVariable("WINAKASE_DEBUG_WELCOME"); // testing aid: saves how it looks, chooses nothing
  if (picture.isEmpty()) {
    if (!qEnvironmentVariableIsEmpty("WINAKASE_INSTANCE") || QFile::exists(seen)) return true;
    // From before there was a welcome: they know it.
    if (QFile::exists(paths().home + QStringLiteral("/.config/winakase/shell.json"))) {
      write(seen, "Winakase was here before its first-start window.\n");
      return true;
    }
  }
  Welcome choice;
  choice.needsGit = git::findBash().empty() || !picture.isEmpty();
  choice.installed = paths().installed || !picture.isEmpty();
  choice.mark = QUrl::fromLocalFile(paths().resources + QStringLiteral("/branding/winakase-mark.svg")).toString();
  // A new computer has no Nerd Font yet.
  choice.font = qs::fonts::monospace();
  for (const char* family : {"Cascadia Mono", "Consolas"})
    if (choice.font.isEmpty() && QFontDatabase::hasFamily(QLatin1String(family))) choice.font = QLatin1String(family);
  bool go = false;
  {
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("choice"), &choice);
    engine.load(QUrl::fromLocalFile(paths().resources + QStringLiteral("/windows/welcome/Welcome.qml")));
    auto* window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) return true; // never in the way
    QEventLoop loop;
    QObject::connect(&choice, &Welcome::done, &loop, [&](bool start) {
      go = start;
      loop.quit();
    });
    if (!picture.isEmpty())
      QTimer::singleShot(800, &loop, [&] {
        window->grabWindow().save(picture);
        loop.quit();
      });
    window->requestActivate();
    loop.exec();
    window->hide();
  }
  if (!picture.isEmpty() || !go) return false;
  write(seen, "The first-start window was shown. Delete this file to see it again.\n");
  // The questions asked otherwise are answered.
  write(run + QStringLiteral("/git-asked"), "Asked in the first-start window.\n");
  write(run + QStringLiteral("/wallpapers-asked"), "Asked in the first-start window.\n");
  write(paths().data + QStringLiteral("/updates/mode"), choice.updates ? "on\n" : "ask\n");
  if (choice.installed) setSignIn(choice.signIn);
  const bool wallpapers = choice.wallpapers;
  if (choice.needsGit && choice.git) installGit(wallpapers);
  else if (wallpapers && !choice.needsGit) QTimer::singleShot(5000, qApp, fetchWallpapers);
  return true;
}

void followReleases() {
  if (!paths().installed || !qEnvironmentVariableIsEmpty("WINAKASE_INSTANCE")) return;
  const auto look = [] { qs::launchDetached({QStringLiteral("winakase-release"), QStringLiteral("daily")}); };
  QTimer::singleShot(120000, qApp, look); // not among everything a start does
  auto* timer = new QTimer(qApp);
  timer->setInterval(6 * 3600 * 1000); // the script looks once a day at most
  QObject::connect(timer, &QTimer::timeout, qApp, look);
  timer->start();
}

} // namespace winakase
