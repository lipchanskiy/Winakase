// winakase-shell: hosts Omarchy's Quickshell desktop on Windows.
//
// Loads the staged Omarchy shell.qml against Windows re-implementations of the
// Quickshell modules, runs winakase-wm (workspaces + hotkeys) behind the Hyprland
// API, and records every external command the shell runs.

#include "bindings.h"
#include "record.h"
#include "webcam.h"
#include "userkeys.h"
#include "bridge.h"
#include "clicommands.h"
#include "gitoffer.h"
#include "log.h"
#include "qs/appbar.h"
#include "qs/commands.h"
#include "qs/menustate.h"
#include "qs/bluetooth.h"
#include "qs/display.h"
#include "qs/fonts.h"
#include "qs/media.h"
#include "qs/power.h"
#include "qs/themeapps.h"
#include "qs/hyprland.h"
#include "qs/io.h"
#include "qs/register.h"
#include "qs/audio.h"
#include "qs/networking.h"
#include "qs/awake.h"
#include "qs/screensaver.h"
#include "qs/timers.h"
#include "qs/tray.h"
#include "qs/wintoasts.h"
#include "paths.h"

#include <cstdio>
#include "qs/apps.h"
#include <QFileSystemWatcher>
#include <QJSValue>
#include "selftest.h"
#include "welcome.h"
#include "stage.h"
#include "wm/hotkeys.h"
#include "wm/wm.h"

#include <QAbstractNativeEventFilter>
#include <QMouseEvent>
#include <QQuickItem>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QtPlugin>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <private/qqmlmetatype_p.h>
#include <QQuickItem>
#include <QQuickWindow>
#include <functional>
#include <QQuickWindow>
#include <QDateTime>
#include <QTimer>

#include <QWinEventNotifier>

#include <cstdio>
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <combaseapi.h>
#include <cstring>
#include <tlhelp32.h>

using namespace winakase;

Q_IMPORT_PLUGIN(WebpPlugin) // src/webp.cpp

namespace {

QString gJournal;
QString gBannerJournal;

// Routes the shell's AppBar notifications to the bar they are for.
class AppBarEvents : public QAbstractNativeEventFilter {
public:
  bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override {
    if (type != "windows_generic_MSG") return false;
    const MSG* msg = static_cast<MSG*>(message);
    if (msg->message == WM_SETTINGCHANGE && msg->wParam == SPI_SETWORKAREA) {
      // The work area changed (Explorer applied a bar's edge, a monitor came, ...): the
      // tiles follow it. Every window of ours hears it: once is enough.
      static bool pending = false;
      if (!pending) {
        pending = true;
        QTimer::singleShot(150, [] {
          pending = false;
          if (auto* wm = wm::WindowManager::instance()) wm->relayoutShown();
        });
      }
      return false;
    }
    if (msg->message != qs::AppBar::callbackMessage()) return false;
    auto* bar = qs::AppBar::forWindow(reinterpret_cast<quintptr>(msg->hwnd));
    return bar && bar->handleCallback(msg->wParam, msg->lParam);
  }
};

// Last line of defence: never leave windows hidden behind a crashed WM.
LONG WINAPI crashHandler(EXCEPTION_POINTERS* info) {
  // Where it happened: module and offset, for a symbolized look later (RelWithDebInfo).
  if (info && info->ExceptionRecord) {
    void* at = info->ExceptionRecord->ExceptionAddress;
    HMODULE module = nullptr;
    wchar_t name[MAX_PATH] = L"?";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(at), &module))
      GetModuleFileNameW(module, name, MAX_PATH);
    qCritical("crash: exception 0x%08lx at %ls+0x%llx (thread %lu)", info->ExceptionRecord->ExceptionCode, name,
              static_cast<unsigned long long>(reinterpret_cast<quintptr>(at) - reinterpret_cast<quintptr>(module)), GetCurrentThreadId());
  }
  if (!gJournal.isEmpty()) wm::WindowManager::restoreFromJournal(gJournal);
  if (!gBannerJournal.isEmpty()) qs::wintoasts::restoreBanners(gBannerJournal);
  return EXCEPTION_CONTINUE_SEARCH;
}

// Ctrl+C, a closed console window, logoff or shutdown end the process without
// aboutToQuit: put every window back from the journal before Windows ends it.
BOOL WINAPI consoleHandler(DWORD event) {
  if (!gJournal.isEmpty()) {
    const int n = wm::WindowManager::restoreFromJournal(gJournal);
    qInfo("console event %lu: restored %d window(s)", event, n);
  }
  if (!gBannerJournal.isEmpty()) qs::wintoasts::restoreBanners(gBannerJournal);
  return FALSE; // and let the default handler end the process
}

void captureWindows(const QString& dir) {
  QDir().mkpath(dir);
  int n = 0;
  for (auto* window : QGuiApplication::topLevelWindows()) {
    auto* quick = qobject_cast<QQuickWindow*>(window);
    if (!quick || !quick->isVisible()) continue;
    const QImage image = quick->grabWindow().convertToFormat(QImage::Format_ARGB32);
    int opaque = 0;
    for (int y = 0; y < image.height(); y += 4) {
      for (int x = 0; x < image.width(); x += 4) opaque += qAlpha(image.pixel(x, y)) > 0;
    }
    const int samples = qMax(1, (image.width() / 4 + 1) * (image.height() / 4 + 1));
    const QString title = quick->title().isEmpty() ? QStringLiteral("untitled") : quick->title();
    const QString name = QStringLiteral("%1/%2-%3-%4x%5.png").arg(dir).arg(n++).arg(title).arg(quick->width()).arg(quick->height());
    image.save(name);
    qInfo("window %s at %d,%d %dx%d painted=%d%% clickThrough=%d topmost=%d", qPrintable(title), quick->x(), quick->y(),
          quick->width(), quick->height(), 100 * opaque / samples,
          int(quick->flags().testFlag(Qt::WindowTransparentForInput)), int(quick->flags().testFlag(Qt::WindowStaysOnTopHint)));
  }
}

} // namespace

int main(int argc, char* argv[]) {
  if (argc > 1 && !std::strcmp(argv[1], "--record")) {
    int count = 0;
    wchar_t** words = CommandLineToArgvW(GetCommandLineW(), &count);
    return recordMain(count, words);
  }
  if (argc > 1 && !std::strcmp(argv[1], "--webcam")) {
    int count = 0;
    wchar_t** words = CommandLineToArgvW(GetCommandLineW(), &count);
    return webcamMain(count, words);
  }
  // Pictures for Omarchy's scripts, in a process of their own: large ones take a while.
  if (argc > 1 && !std::strcmp(argv[1], "--image")) {
    QCoreApplication app(argc, argv); // no windows: images need no more
    initPaths({});
    const QStringList words = app.arguments().mid(2);
    if (words.size() == 3 && words[0] == QLatin1String("background")) return drawBackground(words[1], words[2]) ? 0 : 1;
    if (words.size() == 5 && words[0] == QLatin1String("thumbnail")) return drawThumbnail(words[1], words[2], QSize(words[3].toInt(), words[4].toInt())) ? 0 : 1;
    return 2;
  }
  // Windows takes COM apart, and its libraries out of memory, when the last thread that uses
  // it is done. Some of them (the radios' ones) have threads of their own still running then,
  // and Winakase crashed as it quit. This keeps COM until the process is gone.
  CO_MTA_USAGE_COOKIE untilTheEnd;
  CoIncrementMTAUsage(&untilTheEnd);
  // For `winakase uninstall`: Windows and the apps as they were before the first theme.
  if (argc > 1 && !std::strcmp(argv[1], "--restore-looks")) {
    QGuiApplication app(argc, argv);
    initPaths({});
    qputenv("HOME", qs::posixPath(paths().home).toUtf8());
    qs::fonts::useMonospace();
    const QStringList errors = qs::themeapps::restoreAll();
    for (const QString& e : errors) std::fprintf(__acrt_iob_func(2), "%s\n", qPrintable(e));
    return errors.isEmpty() ? 0 : 1;
  }
  // The screensaver, started by Winakase.scr or the menu: <the process it ends with> [window].
  if (argc > 2 && !std::strcmp(argv[1], "--screensaver")) {
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    initPaths({});
    qputenv("HOME", qs::posixPath(paths().home).toUtf8());
    qs::fonts::useMonospace();
    return qs::screensaver::show(paths().home, paths().data + QStringLiteral("/stage/omarchy"), QByteArray(argv[2]).toUInt(), argc > 3 ? quintptr(QByteArray(argv[3]).toULongLong()) : 0);
  }
  // A GUI build run from a terminal (--restore, --icon-test): print to that terminal.
  if (!GetConsoleWindow() && GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN && AttachConsole(ATTACH_PARENT_PROCESS)) {
    // stdout/stderr are #undef-ed by qs/io.h (Quickshell names); the CRT streams directly.
    std::freopen("CONOUT$", "w", __acrt_iob_func(1));
    std::freopen("CONOUT$", "w", __acrt_iob_func(2));
  }
  QQuickWindow::setDefaultAlphaBuffer(true);
  // Omarchy styles every control itself on top of the Basic style (what Quickshell gets on
  // Linux). The default on Windows is the native style, which refuses those customizations
  // and draws native scrollbars and fields over Omarchy's look.
  qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
  // Every window renders on the GUI thread, so all can share one Direct3D device
  // (sharedGraphicsDevice in qs/windows.cpp): a device per window cost each 17 driver
  // threads and 100 MB and more.
  if (qEnvironmentVariableIsSet("WINAKASE_TEST_MONITORS")) SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // Qt does it but offscreen
  if (!qEnvironmentVariableIsSet("QSG_RENDER_LOOP") && qEnvironmentVariable("WINAKASE_SHARED_DEVICE") != QLatin1String("0"))
    qputenv("QSG_RENDER_LOOP", "basic");
  QQuickWindow::setGraphicsApi(qEnvironmentVariable("QT_QPA_PLATFORM") == QLatin1String("offscreen") ? QSGRendererInterface::Software : QSGRendererInterface::Direct3D11);
  QGuiApplication app(argc, argv);
  app.setApplicationName(QStringLiteral("winakase-shell"));
  app.setQuitOnLastWindowClosed(false);
  AppBarEvents appBarEvents;
  app.installNativeEventFilter(&appBarEvents);

  // Our mark replaces Omarchy's: the menu button asks for the "omarchy" font's U+E900.
  // Before the command line: where the files are depends only on where the exe is.
  initPaths(qEnvironmentVariable("WINAKASE_OMARCHY_SRC"));
  const int brandFont = QFontDatabase::addApplicationFont(paths().resources + QStringLiteral("/branding/fonts/winakase-symbols.ttf"));
  if (brandFont >= 0) QFont::insertSubstitution(QStringLiteral("omarchy"), QFontDatabase::applicationFontFamilies(brandFont).value(0));

  // Omarchy draws with "monospace", which fontconfig resolves on Linux. Windows has no such
  // alias, and without one the icons come out as other fonts' letters.
  qs::fonts::useMonospace();

  QCommandLineParser cli;
  cli.addHelpOption();
  cli.addOption({QStringLiteral("omarchy"), QStringLiteral("Omarchy checkout to stage."), QStringLiteral("dir")});
  cli.addOption({QStringLiteral("restage"), QStringLiteral("Recopy the Omarchy checkout.")});
  cli.addOption({QStringLiteral("exit-after"), QStringLiteral("Screenshot windows and quit after N seconds."), QStringLiteral("seconds")});
  cli.addOption({QStringLiteral("restore"), QStringLiteral("Show windows a crashed run left hidden, then exit.")});
  cli.addOption({QStringLiteral("no-wm"), QStringLiteral("Don't manage windows or take hotkeys.")});
  cli.addOption({QStringLiteral("quit"), QStringLiteral("Quit the running shell, wait until it has, then exit.")});
  cli.addOption({QStringLiteral("prepare-commands"), QStringLiteral("Prepare the commands `winakase` runs, then exit (no UI).")});
  cli.addOption({QStringLiteral("icon-test"), QStringLiteral("Save some apps' icons as PNG into <dir>, then exit (no UI, no stage)."),
                 QStringLiteral("dir")});
  cli.addOption({QStringLiteral("screensaver-test"), QStringLiteral("Save pictures of the screensaver's effects into <dir>, then exit."), QStringLiteral("dir")});
  cli.process(app);
  if (cli.isSet(QStringLiteral("screensaver-test"))) {
    const QString dir = cli.value(QStringLiteral("screensaver-test"));
    QDir().mkpath(dir);
    QFile logo(paths().resources + QStringLiteral("/branding/overlay/logo.txt"));
    if (!logo.open(QIODevice::ReadOnly)) return 1;
    return qs::screensaver::savePictures(QString::fromUtf8(logo.readAll()), dir) > 0 ? 0 : 1;
  }
  if (cli.isSet(QStringLiteral("icon-test"))) {
    // Diagnostics that touch nothing of a running shell: no stage, no log, no windows.
    const QString dir = cli.value(QStringLiteral("icon-test"));
    QDir().mkpath(dir);
    qs::DesktopEntries entries(dir + QStringLiteral("/shell.json"));
    entries.refresh();
    qs::AppIconProvider icons;
    int n = 0;
    for (QObject* o : entries.applications()->values()) {
      auto* e = qobject_cast<qs::DesktopEntry*>(o);
      if (!e || n >= 16) continue;
      QSize size;
      const QImage image = icons.requestImage(e->id, &size, QSize(64, 64));
      int transparent = 0;
      for (int y = 0; y < image.height(); y++)
        for (int x = 0; x < image.width(); x++) transparent += qAlpha(image.pixel(x, y)) == 0;
      image.save(QStringLiteral("%1/%2.png").arg(dir).arg(e->id));
      std::printf("%s %dx%d transparent=%d%%\n", qPrintable(e->id), image.width(), image.height(),
                  image.isNull() ? 0 : 100 * transparent / (image.width() * image.height()));
      n++;
    }
    return 0;
  }

  if (!cli.value(QStringLiteral("omarchy")).isEmpty()) initPaths(QDir::fromNativeSeparators(cli.value(QStringLiteral("omarchy"))));
  QDir().mkpath(paths().data + QStringLiteral("/run"));
  gJournal = paths().data + QStringLiteral("/run/hidden-windows");
  gBannerJournal = paths().data + QStringLiteral("/run/notification-banners");
  if (cli.isSet(QStringLiteral("prepare-commands"))) {
    const QString stage = paths().data + QStringLiteral("/stage");
    if (!prepareCommands(paths().omarchy, stage + QStringLiteral("/bin"))) return 2;
    return 0;
  }
  if (cli.isSet(QStringLiteral("restore"))) {
    const int n = wm::WindowManager::restoreFromJournal(gJournal);
    const int banners = qs::wintoasts::restoreBanners(gBannerJournal);
    std::printf("restored %d windows, %d notification banner settings\n", n, banners);
    return 0;
  }
  // One shell per user session: a second one would fight the first for the windows, the
  // hotkeys and the taskbar. The mutex is held until the process ends, a crash included.
  // Except a test one without a screen (tools/test/headless.sh), which takes neither.
  // Asked to quit, a test shell by its name alone: never the user's in its place.
  const std::wstring instance = cli.isSet(QStringLiteral("quit")) || QGuiApplication::platformName() == QLatin1String("offscreen") ? qEnvironmentVariable("WINAKASE_INSTANCE").toStdWString() : std::wstring();
  const std::wstring instanceMutex = L"Local\\Winakase.Shell" + instance, quitEvent = L"Local\\Winakase.Quit" + instance;
  const wchar_t* kInstanceMutex = instanceMutex.c_str();
  const wchar_t* kQuitEvent = quitEvent.c_str();
  if (cli.isSet(QStringLiteral("quit"))) {
    HANDLE quit = OpenEventW(EVENT_MODIFY_STATE, FALSE, kQuitEvent);
    HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, kInstanceMutex);
    if (!quit || !running) {
      std::printf("Winakase is not running\n");
      return 0;
    }
    SetEvent(quit);
    // It restores every window on the way out; that takes a moment.
    const DWORD waited = WaitForSingleObject(running, 30000);
    const bool ended = waited == WAIT_OBJECT_0 || waited == WAIT_ABANDONED;
    std::printf(ended ? "Winakase has quit\n" : "Winakase did not quit within 30 s\n");
    return ended ? 0 : 1;
  }
  CreateMutexW(nullptr, TRUE, kInstanceMutex);
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    std::printf("Winakase is already running (winakase-shell --quit ends it)\n");
    return 3;
  }
  // winakase-shell --quit: the same exit as the menu's Quit.
  auto* quitRequest = new QWinEventNotifier(CreateEventW(nullptr, FALSE, FALSE, kQuitEvent), &app);
  QObject::connect(quitRequest, &QWinEventNotifier::activated, &app, [] {
    qInfo("quit requested by winakase-shell --quit");
    QGuiApplication::quit();
  });

  SetUnhandledExceptionFilter(crashHandler);
  SetConsoleCtrlHandler(consoleHandler, TRUE);

  QDir().mkpath(winakase::paths().data);
  installLog(winakase::paths().data + QStringLiteral("/winakase.log"));
  qInfo("winakase %s (%s): files in %s, state in %s, home %s", qPrintable(winakase::paths().version),
        winakase::paths().installed ? "installed" : "source tree", qPrintable(winakase::paths().resources),
        qPrintable(winakase::paths().data), qPrintable(winakase::paths().home));
  StagePaths paths;
  if (!prepareStage(winakase::paths().omarchy, cli.isSet(QStringLiteral("restage")), paths)) {
    qCritical("cannot stage Omarchy from %s", qPrintable(winakase::paths().omarchy));
    return 2;
  }

  // What the Omarchy session environment provides on Linux. Paths are handed to QML in
  // POSIX shape ("/C:/...") because Omarchy assumes absolute paths start with "/"
  // (e.g. "file://" + path). The host maps them back with qs::nativePath().
  // What the user's own HOME was (usually unset on Windows), for scripts that start the
  // user's programs: those must not inherit the shell's sandbox HOME.
  qputenv("WINAKASE_USER_HOME", qgetenv("HOME"));
  qputenv("HOME", qs::posixPath(paths.home).toUtf8());
  qputenv("WINAKASE_VERSION", winakase::paths().version.toUtf8());
  qputenv("WINAKASE_EXE", QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + QStringLiteral("/winakase.exe")).toUtf8());
  qputenv("WINAKASE_WALLPAPERS", QDir::toNativeSeparators(paths.sandbox + QStringLiteral("/wallpapers")).toUtf8());
  qputenv("OMARCHY_PATH", qs::posixPath(paths.omarchy).toUtf8());
  qputenv("XDG_RUNTIME_DIR", qs::posixPath(paths.sandbox + QStringLiteral("/run")).toUtf8());
  // LC_MEASUREMENT, as a Linux session sets it: Omarchy picks Celsius or Fahrenheit (and
  // other units) by its country. Qt's locale name follows Windows' regional format alone,
  // so "English (United States)" in Poland would read as Fahrenheit. Name a locale for
  // the user's home country ("Country or region"), unless they changed the measurement
  // system by hand: a choice of theirs wins.
  if (!qEnvironmentVariableIsSet("LC_ALL") && !qEnvironmentVariableIsSet("LC_MEASUREMENT")) {
    wchar_t measure[4] = {}, formatDefault[4] = {};
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IMEASURE, measure, 4);
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IMEASURE | LOCALE_NOUSEROVERRIDE, formatDefault, 4);
    wchar_t geo[16] = {};
    GetUserDefaultGeoName(geo, 16);
    const QString home = QString::fromWCharArray(geo).toUpper();
    const QString language = QLocale::system().name().section(QLatin1Char('_'), 0, 0);
    // Countries Omarchy reads as imperial.
    static const QStringList imperial{QStringLiteral("US"), QStringLiteral("LR"), QStringLiteral("MM")};
    QString region = home.size() == 2 ? home : QLocale::system().name().section(QLatin1Char('_'), 1, 1);
    const bool chosen = measure[0] && measure[0] != formatDefault[0];
    if (chosen) {
      const bool us = measure[0] == L'1';
      if (us) region = QStringLiteral("US");
      else if (imperial.contains(region)) region = QStringLiteral("GB");
    }
    const QString value = (language.isEmpty() ? QStringLiteral("en") : language) + QLatin1Char('_') + (region.isEmpty() ? QStringLiteral("US") : region);
    qputenv("LC_MEASUREMENT", value.toUtf8());
    qInfo("locale: measurement %s (home %s, %s)", qPrintable(value), qPrintable(home), chosen ? "units chosen in Windows" : "units by country");
  }
  // No startup cover. On Omarchy it carries the boot splash over until the wallpaper is
  // up; Windows has no boot splash to continue, so it would only hide the desktop. Take
  // Omarchy's own "shell restarted within this session" path, which skips it: a session
  // id, and the marker saying the intro for that session already ran.
  qputenv("OMARCHY_STARTUP_NO_INTRO", "1");
  qputenv("OMARCHY_SESSION_ID", "winakase");
  {
    const QString marker = paths.home + QStringLiteral("/.local/state/omarchy/background-intro.session-id");
    QDir().mkpath(QFileInfo(marker).absolutePath());
    QFile file(marker);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write("winakase\n");
  }
  QDir().mkpath(paths.sandbox + QStringLiteral("/run"));

  qs::setSandbox(paths.omarchy, paths.home);
  qs::setCommandRoot(winakase::paths().resources + QStringLiteral("/windows/bin"), paths.sandbox + QStringLiteral("/stage/bin"));
  qs::registerModules(winakase::paths().resources + QStringLiteral("/stubs"), qs::posixPath(paths.shell), qs::posixPath(paths.home));

  wm::WindowManager windowManager(gJournal);
  wm::Hotkeys hotkeys;
  const bool manageWindows = !cli.isSet(QStringLiteral("no-wm")) && QGuiApplication::platformName() != QLatin1String("offscreen");
  // Before anything on the desktop changes.
  if (manageWindows || qEnvironmentVariableIsSet("WINAKASE_DEBUG_WELCOME")) {
    if (!welcome()) return 0;
  }
  // Window rules: Omarchy's for the apps of Windows, then the user's, read again when saved.
  const QString hyprDir = paths.home + QStringLiteral("/.config/hypr");
  const QStringList ruleFiles{winakase::paths().resources + QStringLiteral("/windows/hypr/windows.lua"), hyprDir + QStringLiteral("/looknfeel.lua"),
                              hyprDir + QStringLiteral("/hyprland.lua")};
  if (!QFileInfo::exists(ruleFiles.last()) && QDir().mkpath(hyprDir))
    QFile::copy(winakase::paths().resources + QStringLiteral("/windows/hypr/hyprland.lua"), ruleFiles.last());
  windowManager.loadRules(ruleFiles);
  if (manageWindows || (!cli.isSet(QStringLiteral("no-wm")) && qEnvironmentVariableIsSet("WINAKASE_TEST_MONITORS"))) windowManager.start(); // the latter: wm/monitors.cpp
  qs::Hyprland hyprland(&windowManager);
  qs::registerHyprland(&hyprland);
  qs::timers::start(paths.sandbox + QStringLiteral("/run/timers.json"));
  qs::followStayAwake(paths.home + QStringLiteral("/.local/state/omarchy/indicators"));
  qs::screensaver::prepare(paths.home, paths.omarchy, paths.sandbox);
  startBridge();
  offerGit();
  offerWallpapers();
  if (manageWindows) followReleases();
  // The notification area: with the taskbar gone the bar's tray shows it.
  qs::Pipewire audio;
  qs::registerAudio(&audio);
  audio.start();
  qs::Networking networking;
  qs::registerNetworking(&networking);
  networking.start();
  qs::PowerProfiles powerProfiles;
  powerProfiles.start();
  qs::UPower power;
  qs::registerPower(&power, &powerProfiles);
  power.start();
  qs::Bluetooth bluetooth;
  qs::registerBluetooth(&bluetooth);
  bluetooth.start();
  qs::display::start();
  QObject::connect(&app, &QGuiApplication::aboutToQuit, [] { qs::display::stop(); });
  qs::Mpris media(paths.sandbox + QStringLiteral("/run/covers"));
  qs::registerMedia(&media);
  // The apps Windows lists in Start, for the dock, the app grid and the menu. Read before
  // QML so the dock's first pins (from the taskbar) are in shell.json when it loads.
  qs::DesktopEntries apps(paths.home + QStringLiteral("/.config/omarchy/shell.json"));
  qs::registerApps(&apps);
  apps.setIcons(paths.home + QStringLiteral("/.local/state/omarchy/current/icons"), winakase::paths().resources + QStringLiteral("/windows/icons.txt"));
  apps.refresh();
  media.start(); // names its players by the apps
  qs::followAccountPath(&app);
  // Installs and uninstalls: Windows tells of them, and their shortcuts come and go.
  apps.watch();
  QFileSystemWatcher startMenu;
  for (const QString& dir : {qEnvironmentVariable("APPDATA") + QStringLiteral("/Microsoft/Windows/Start Menu/Programs"),
                             qEnvironmentVariable("ProgramData") + QStringLiteral("/Microsoft/Windows/Start Menu/Programs")}) {
    if (QFileInfo::exists(dir)) startMenu.addPath(dir);
  }
  QObject::connect(&startMenu, &QFileSystemWatcher::directoryChanged, &apps, &qs::DesktopEntries::changed);
  qs::SystemTray tray;
  qs::registerTray(&tray);
  if (!qEnvironmentVariableIsSet("WINAKASE_NO_TRAY")) tray.start();
  // Windows' notifications into Omarchy's deck (WINAKASE_NO_TOASTS=1: not followed).
  if (!qEnvironmentVariableIsSet("WINAKASE_NO_TOASTS")) {
    qs::wintoasts::start(gBannerJournal);
    QObject::connect(&app, &QGuiApplication::aboutToQuit, [] { qs::wintoasts::stop(); });
  }
  QObject::connect(&app, &QGuiApplication::aboutToQuit, [&] { windowManager.restoreAll(); });

  QQmlApplicationEngine engine;
  // Qt 6.12 brought a Color of its own, in QtQuick, and the engine takes a type written in
  // C++ before a singleton written in QML, whatever the order of the imports. Plugins mean
  // the theme's by it (qs.Commons), so Qt's goes.
  {
    QQmlComponent quick(&engine);
    quick.setData("import QtQuick\nItem {}", QUrl());
    delete quick.create();
    const QQmlType color = QQmlMetaType::qmlType(QHashedStringRef(QStringLiteral("Color")), QHashedStringRef(QStringLiteral("QtQuick")), QTypeRevision::fromVersion(6, 12));
    if (color.isValid()) QQmlMetaType::unregisterType(color.index());
  }
  // Where Omarchy's package has its files, for the plugins that import them from there.
  struct Installed : QQmlAbstractUrlInterceptor {
    QString omarchy;
    QUrl intercept(const QUrl& url, DataType) override {
      static const QString there = QStringLiteral("/usr/share/omarchy/");
      return url.isLocalFile() && url.path().startsWith(there) ? QUrl::fromLocalFile(omarchy + url.path().mid(there.size() - 1)) : url;
    }
  };
  static Installed installed;
  installed.omarchy = paths.omarchy;
  engine.addUrlInterceptor(&installed);
  engine.addImportPath(paths.imports);
  engine.addImageProvider(QStringLiteral("wintray"), new qs::TrayImageProvider);
  engine.addImageProvider(QStringLiteral("qsimage"), new qs::TrayImageProvider);
  engine.addImageProvider(QStringLiteral("appicon"), new qs::AppIconProvider);
  engine.load(QUrl::fromLocalFile(paths.shell + QStringLiteral("/shell.qml")));
  if (engine.rootObjects().isEmpty()) {
    qCritical("shell.qml failed to load");
    writeCommandReport(paths.sandbox + QStringLiteral("/commands.tsv"));
    return 1;
  }
  qInfo("shell.qml loaded");
  // omarchy-shell calls (the menu's Apps, panels, refreshes): what Omarchy's socket does.
  qs::setIpcCall([&engine](const QString& target, const QString& method, const QStringList& args, QString* output) {
    QObject* registry = engine.singletonInstance<QObject*>("qs.Commons", "IpcRegistry");
    if (!registry) return false;
    QVariantList list;
    for (const QString& a : args) list << a;
    QVariant ret;
    if (!QMetaObject::invokeMethod(registry, "call", Q_RETURN_ARG(QVariant, ret), Q_ARG(QVariant, target), Q_ARG(QVariant, method),
                                   Q_ARG(QVariant, QVariant(list))))
      return false;
    const QVariantMap answer = ret.toMap().isEmpty() ? ret.value<QJSValue>().toVariant().toMap() : ret.toMap();
    if (output) *output = answer.value(QStringLiteral("output")).toString();
    return answer.value(QStringLiteral("ran")).toBool();
  });
  if (qEnvironmentVariableIsSet("WINAKASE_IPC_SELFTEST")) {
    // Testing aid: one omarchy-shell call through the bridge, as a menu row makes it.
    QTimer::singleShot(4000, [] {
      qs::BuiltinResult r;
      qs::runBuiltin({QStringLiteral("bash"), QStringLiteral("-lc"), QStringLiteral("omarchy-shell shell ping")}, r);
      qInfo("ipc selftest: exit %d out '%s' err '%s'", r.exitCode, r.out.trimmed().constData(), r.err.trimmed().constData());
      qs::BuiltinResult keys;
      qs::runBuiltin({QStringLiteral("omarchy-menu-keybindings"), QStringLiteral("--records")}, keys);
      const QList<QByteArray> lines = keys.out.trimmed().split('\n');
      qInfo("ipc selftest: %d keybinding records, first '%s'", int(lines.size()), lines.value(0).constData());
      // Menu rows' actions, exactly as Util.execDetached hands them over; several
      // separated by " | ", two seconds apart.
      const QStringList actions = qEnvironmentVariable("WINAKASE_MENU_SELFTEST").split(QStringLiteral(" | "), Qt::SkipEmptyParts);
      for (int i = 0; i < actions.size(); i++) {
        const QString action = actions[i];
        QTimer::singleShot(2000 * i, [action] {
          qs::launchDetached({QStringLiteral("env"), QStringLiteral("-u"), QStringLiteral("MALLOC_CONF"), QStringLiteral("-u"),
                              QStringLiteral("QT_QPA_PLATFORMTHEME"), QStringLiteral("bash"), QStringLiteral("-lc"), action});
          qInfo("menu selftest: launched '%s'", qPrintable(action));
        });
      }
    });
  }

  // A test shell without a screen has the bindings too, to list and run, but not the keys.
  if (manageWindows || QGuiApplication::platformName() == QLatin1String("offscreen")) {
    const auto shellRoot = [&engine]() -> QObject* { return engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().first(); };
    setupBindings(hotkeys, windowManager, paths.omarchy, shellRoot);
    // The user's own on top, read again when the file is saved.
    const QString keysFile = paths.home + QStringLiteral("/.config/hypr/bindings.lua");
    if (!QFileInfo::exists(keysFile) && QDir().mkpath(QFileInfo(keysFile).path())) QFile::copy(paths.omarchy + QStringLiteral("/config/hypr/bindings.lua"), keysFile);
    applyUserKeys(hotkeys, keysFile, shellRoot);
    auto* keysWatcher = new QFileSystemWatcher({QFileInfo(keysFile).path()}, &app);
    if (QFileInfo::exists(keysFile)) keysWatcher->addPath(keysFile);
    const auto rulesState = [ruleFiles] {
      QList<QDateTime> at;
      for (const QString& f : ruleFiles) at << QFileInfo(f).lastModified();
      return at;
    };
    auto* rulesTimer = new QTimer(&app);
    rulesTimer->setSingleShot(true);
    rulesTimer->setInterval(300);
    for (const QString& f : ruleFiles)
      if (QFileInfo::exists(f)) keysWatcher->addPath(f);
    QObject::connect(keysWatcher, &QFileSystemWatcher::fileChanged, rulesTimer, qOverload<>(&QTimer::start));
    QObject::connect(keysWatcher, &QFileSystemWatcher::directoryChanged, rulesTimer, qOverload<>(&QTimer::start));
    QObject::connect(rulesTimer, &QTimer::timeout, &app, [&windowManager, keysWatcher, ruleFiles, rulesState, seen = rulesState()]() mutable {
      for (const QString& f : ruleFiles)
        if (QFileInfo::exists(f)) keysWatcher->addPath(f);
      if (const auto now = rulesState(); now != seen) seen = now;
      else return;
      const QStringList problems = windowManager.loadRules(ruleFiles);
      if (!problems.isEmpty())
        qs::launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("-u"), QStringLiteral("critical"), QStringLiteral("Window rules"),
                            problems.mid(0, 5).join(QLatin1Char('\n'))});
    });
    auto* keysTimer = new QTimer(&app); // editors save in several steps
    keysTimer->setSingleShot(true);
    keysTimer->setInterval(300);
    QObject::connect(keysWatcher, &QFileSystemWatcher::fileChanged, keysTimer, qOverload<>(&QTimer::start));
    QObject::connect(keysWatcher, &QFileSystemWatcher::directoryChanged, keysTimer, qOverload<>(&QTimer::start));
    QObject::connect(keysTimer, &QTimer::timeout, &app, [&hotkeys, &windowManager, keysWatcher, keysFile, shellRoot, omarchy = paths.omarchy,
                                                         seen = QFileInfo(keysFile).lastModified()]() mutable {
      if (QFileInfo::exists(keysFile)) keysWatcher->addPath(keysFile);
      if (const QDateTime now = QFileInfo(keysFile).lastModified(); now != seen) seen = now;
      else return;
      hotkeys.clear();
      setupBindings(hotkeys, windowManager, omarchy, shellRoot);
      const QStringList problems = applyUserKeys(hotkeys, keysFile, shellRoot);
      if (!problems.isEmpty())
        qs::launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("-u"), QStringLiteral("critical"), QStringLiteral("bindings.lua"),
                            problems.mid(0, 5).join(QLatin1Char('\n'))});
    });
    if (manageWindows) hotkeys.start();
    // Omarchy's qconsole.lua: a console with nothing in it gets the default agent, or the
    // agents panel to choose one; or a terminal (Setup > Keyboard > Qconsole).
    QObject::connect(&windowManager, &wm::WindowManager::consoleEmpty, &app,
                     [] {
                       if (qs::menustate::consoleStarts() == QLatin1String("terminal")) qs::launchDetached({QStringLiteral("omarchy-launch-terminal")});
                       else qs::launchDetached({QStringLiteral("omarchy-agent"), QStringLiteral("--pick")});
                     });
    if (qEnvironmentVariableIsSet("WINAKASE_SELFTEST")) QTimer::singleShot(3000, &app, runSelfTest);
  }
  // Testing aid: run one command (a JSON argv) through Quickshell.execDetached's path.
  if (const QByteArray json = qgetenv("WINAKASE_DEBUG_EXEC"); !json.isEmpty()) {
    QTimer::singleShot(2000, &app, [json] {
      QStringList argv;
      for (const auto& v : QJsonDocument::fromJson(json).array()) argv << v.toString();
      qInfo("debug: exec %s", qPrintable(argv.join(QLatin1Char(' '))));
      qs::launchDetached(argv);
    });
  }
  // Testing aid: a click on the bar at x (logical px), delivered to the bar's window
  // inside the process: no real input, so it can't reach anything else on screen.
  // WINAKASE_DEBUG_CLICK=<x>[,<ms>], e.g. 1364,9000 for the audio widget at 1440 wide.
  if (const QStringList click = qEnvironmentVariable("WINAKASE_DEBUG_CLICK").split(QLatin1Char(',')); !click.first().isEmpty()) {
    const int x = click.value(0).toInt();
    QTimer::singleShot(click.value(1, QStringLiteral("9000")).toInt(), &app, [x, &engine] {
      for (auto* window : QGuiApplication::topLevelWindows()) {
        if (window->title() != QLatin1String("winakase-bar") || !window->isVisible()) continue;
        const QPointF local(x, window->height() / 2.0);
        const QPointF global = window->mapToGlobal(local);
        QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &press);
        QCoreApplication::sendEvent(window, &release);
        qInfo("debug: clicked the bar at %d", x);
        // What the opened panel was anchored with (KeyboardPanel: anchorItem, bar).
        for (int delay : {300, 1500, 2800}) QTimer::singleShot(delay, [&engine, delay] {
          QList<QObject*> all;
          for (QObject* r : engine.rootObjects()) all << r << r->findChildren<QObject*>();
          for (auto* w : QGuiApplication::topLevelWindows())
            if (auto* q = qobject_cast<QQuickWindow*>(w)) all << q->contentItem()->findChildren<QObject*>();
          {
            for (QObject* o : all) {
              const QVariant anchor = o->property("anchorItem");
              if (!anchor.isValid()) continue;
              auto str = [](const QVariant& v) {
                QObject* obj = v.value<QObject*>();
                return obj ? QString::fromLatin1(obj->metaObject()->className()) : QStringLiteral("null(%1)").arg(QString::fromLatin1(v.typeName()));
              };
              if (o->property("open").toBool())
                qInfo("debug: open %s: anchorScreenPos=%s screenW=%s barPos=%s centerOnBar=%s contentWidth=%s cardOrigin=%s", o->metaObject()->className(),
                      qPrintable(QVariant(o->property("anchorScreenPos").toPointF()).toString() + QString::number(o->property("anchorScreenPos").toPointF().x())),
                      qPrintable(o->property("screenW").toString()), qPrintable(o->property("barPos").toString()),
                      qPrintable(o->property("centerOnBar").toString()), qPrintable(o->property("contentWidth").toString()),
                      qPrintable(QString::number(o->property("cardOrigin").toPointF().x()) + QStringLiteral(" morph=") + o->property("morph").toString() +
                                 QStringLiteral(" morphFromX=") + QString::number(o->property("morphFrom").toRectF().x())));
              if (delay == 2800) {
                for (QQuickItem* it : o->findChildren<QQuickItem*>()) {
                  if (!QString::fromLatin1(it->metaObject()->className()).startsWith(QLatin1String("BorderSurface")) || it->parentItem() == nullptr || qstrcmp(it->parentItem()->metaObject()->className(), "QQuickRootItem")) continue;
                  const QPointF sp = it->mapToScene(QPointF(0, 0));
                  qInfo("debug: +%dms %s open=%d card x=%.0f opacity=%.2f winVisible=%d win=%p scene=%.0f,%.0f parent=%s window=%s at %d,%d %dx%d", delay,
                        o->metaObject()->className(), o->property("open").toBool(), it->x(), it->opacity(), it->window() && it->window()->isVisible(), (void*)it->window(), sp.x(), sp.y(),
                        it->parentItem() ? it->parentItem()->metaObject()->className() : "none",
                        it->window() ? qPrintable(it->window()->title()) : "none", it->window() ? it->window()->x() : -1,
                        it->window() ? it->window()->y() : -1, it->window() ? it->window()->width() : -1, it->window() ? it->window()->height() : -1);
                }
              }
              qInfo("debug: %s: anchorItem=%s bar=%s anchorWindow=%s", o->metaObject()->className(),
                    qPrintable(str(anchor)), qPrintable(str(o->property("bar"))), qPrintable(str(o->property("anchorWindow"))));
            }
          }
        });
        return;
      }
    });
  }
  // Health, every 10 minutes: what grows in a long run shows here (a leak's first clue).
  const std::function<void()> logHealth = [&app] {
    PROCESS_MEMORY_COUNTERS_EX mem{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem));
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    int threads = 0;
    if (HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); snap != INVALID_HANDLE_VALUE) {
      THREADENTRY32 te{sizeof(te)};
      for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) threads += te.th32OwnerProcessID == GetCurrentProcessId();
      CloseHandle(snap);
    }
    const auto windows = QGuiApplication::allWindows();
    int visible = 0;
    for (QWindow* w : windows) visible += w->isVisible();
    qInfo("health: private %d MB, %d threads, %lu handles, %d GDI, %d USER, %d windows (%d visible), %d top-level objects",
          int(mem.PrivateUsage >> 20), threads, handles, int(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS)),
          int(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS)), int(windows.size()), visible, int(app.children().size()));
  };
  auto* health = new QTimer(&app);
  QObject::connect(health, &QTimer::timeout, &app, logHealth);
  health->start(10 * 60 * 1000);
  // Testing aid: open a panel the way its bar widget does, e.g. WINAKASE_DEBUG_TOGGLE=omarchy.audio.
  // With WINAKASE_DEBUG_TOGGLE_EVERY_MS it keeps toggling, for what opening and closing
  // costs: a list (omarchy.audio,omarchy.network) takes each in turn for
  // WINAKASE_DEBUG_TOGGLE_COUNT toggles (20), with a health line after each.
  if (const QStringList plugins = qEnvironmentVariable("WINAKASE_DEBUG_TOGGLE").split(QLatin1Char(','), Qt::SkipEmptyParts); !plugins.isEmpty()) {
    const int every = qEnvironmentVariableIntValue("WINAKASE_DEBUG_TOGGLE_EVERY_MS");
    const int count = qEnvironmentVariableIntValue("WINAKASE_DEBUG_TOGGLE_COUNT") > 0 ? qEnvironmentVariableIntValue("WINAKASE_DEBUG_TOGGLE_COUNT") : 20;
    auto toggle = [&engine](const QString& plugin) {
      if (!engine.rootObjects().isEmpty())
        QMetaObject::invokeMethod(engine.rootObjects().first(), "toggle", Q_ARG(QVariant, plugin), Q_ARG(QVariant, QStringLiteral("{}")));
    };
    QTimer::singleShot(qEnvironmentVariableIntValue("WINAKASE_DEBUG_TOGGLE_MS") ? qEnvironmentVariableIntValue("WINAKASE_DEBUG_TOGGLE_MS") : 3000, &app,
                       [&engine, plugins, every, count, toggle, logHealth] {
      logHealth();
      toggle(plugins.first());
      qInfo("debug: toggled %s", qPrintable(plugins.first()));
      if (every <= 0) return;
      auto step = std::make_shared<int>(1);
      auto* again = new QTimer(&engine);
      QObject::connect(again, &QTimer::timeout, &engine, [&engine, plugins, count, toggle, logHealth, step, again] {
        const int index = *step / count;
        if (*step % count == 0) {
          qInfo("debug: after %d toggles of %s", count, qPrintable(plugins.value((index - 1) % plugins.size())));
          logHealth();
          if (qEnvironmentVariableIsSet("WINAKASE_DEBUG_TRIM")) {
            engine.collectGarbage();
            engine.trimComponentCache();
            qInfo("debug: garbage collected, component cache trimmed");
            logHealth();
          }
        }
        if (plugins.size() > 1 && index >= plugins.size()) {
          again->stop();
          return;
        }
        toggle(plugins.value(index % plugins.size()));
        ++*step;
      });
      again->start(every);
    });
  }

  if (cli.isSet(QStringLiteral("exit-after"))) {
    const int ms = cli.value(QStringLiteral("exit-after")).toInt() * 1000;
    QTimer::singleShot(ms, &app, [&] {
      captureWindows(paths.sandbox + QStringLiteral("/captures"));
      writeCommandReport(paths.sandbox + QStringLiteral("/commands.tsv"));
      QGuiApplication::quit();
    });
  }

  QObject::connect(&app, &QGuiApplication::aboutToQuit,
                   [&] { writeCommandReport(paths.sandbox + QStringLiteral("/commands.tsv")); });
  return app.exec();
}
