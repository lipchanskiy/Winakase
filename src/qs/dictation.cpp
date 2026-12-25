#include "dictation.h"

#include "commands.h"
#include "io.h"
#include "../wm/hotkeys.h"
#include "../wm/wm.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>

#include <windows.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <shellapi.h>
#include <shlwapi.h>

namespace winakase::qs::dictation {
namespace {

struct App {
  const char* id;
  const char* name;
  const wchar_t* scheme;       // how it is found: its links' scheme,
  const char* listed;          // or its name in Apps & features
  const char* program;         // of the process that records
  const wchar_t *start, *stop; // links; the same one twice where it only toggles
  const char* switches;        // or its command line's word that toggles
  const char* keys;            // or its shortcut that does, as it is after installing
};
// In the order they are looked for. Superwhisper, Handy and OpenWhispr document theirs;
// Wispr Flow has its links without a word about them. The last four document no way in but
// a shortcut the user knows: ~/.config/winakase/defaults/dictation-keys.
constexpr App kApps[] = {
    {"wispr-flow", "Wispr Flow", L"wispr-flow", nullptr, "wispr flow", L"wispr-flow://start-hands-free", L"wispr-flow://stop-hands-free", nullptr, nullptr},
    {"superwhisper", "Superwhisper", L"superwhisper", "^superwhisper", "superwhisper", L"superwhisper://record/start", L"superwhisper://record/stop", nullptr, nullptr},
    {"handy", "Handy", nullptr, "^Handy$", "handy", nullptr, nullptr, "--toggle-transcription", nullptr},
    {"openwhispr", "OpenWhispr", nullptr, "^OpenWhispr", "openwhispr", nullptr, nullptr, nullptr, "CTRL + SUPER"},
    {"aqua-voice", "Aqua Voice", nullptr, "^Aqua Voice", "aqua", nullptr, nullptr, nullptr, nullptr},
    {"typeless", "Typeless", nullptr, "^Typeless", "typeless", nullptr, nullptr, nullptr, nullptr},
    {"willow", "Willow Voice", nullptr, "^Willow", "willow", nullptr, nullptr, nullptr, nullptr},
    {"voquill", "Voquill", nullptr, "^Voquill", "voquill", nullptr, nullptr, nullptr, nullptr},
};

QString defaults(const char* file) {
  QFile f(nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.config/omarchy/defaults/") + QLatin1String(file));
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readLine()).trimmed() : QString();
}

// "CTRL + SUPER", "ALT + SHIFT + D": pressed and let go.
QList<DWORD> keysOf(const QString& text) {
  static const QHash<QString, DWORD> names{{QStringLiteral("CTRL"), VK_LCONTROL}, {QStringLiteral("RCTRL"), VK_RCONTROL}, {QStringLiteral("SUPER"), VK_LWIN}, {QStringLiteral("WIN"), VK_LWIN},
                                           {QStringLiteral("ALT"), VK_LMENU}, {QStringLiteral("RALT"), VK_RMENU}, {QStringLiteral("SHIFT"), VK_LSHIFT}, {QStringLiteral("RSHIFT"), VK_RSHIFT},
                                           {QStringLiteral("SPACE"), VK_SPACE}, {QStringLiteral("CAPSLOCK"), VK_CAPITAL}, {QStringLiteral("INSERT"), VK_INSERT}, {QStringLiteral("PAUSE"), VK_PAUSE}};
  QList<DWORD> keys;
  for (const QString& part : text.split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
    const QString key = part.trimmed().toUpper();
    if (names.contains(key)) keys << names[key];
    else if (key.size() == 1 && key[0].isLetterOrNumber() && key[0].unicode() < 128) keys << key[0].unicode();
    else if (const int f = key.startsWith(QLatin1Char('F')) ? key.mid(1).toInt() : 0; f >= 1 && f <= 24) keys << DWORD(VK_F1 + f - 1);
    else return {};
  }
  return keys;
}

QString handyProgram() {
  for (const char* base : {"LOCALAPPDATA", "ProgramFiles"})
    for (const char* dir : {"/Handy/handy.exe", "/Programs/Handy/handy.exe"})
      if (const QString path = qEnvironmentVariable(base) + QLatin1String(dir); QFileInfo::exists(path)) return path;
  return {};
}

const App* find(const QString& id) {
  for (const App& app : kApps)
    if (id == QLatin1String(app.id)) return &app;
  return nullptr;
}

QString programOf(DWORD pid) {
  QString name;
  if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
    wchar_t path[1024];
    DWORD size = DWORD(std::size(path));
    if (QueryFullProcessImageNameW(process, 0, path, &size)) name = QFileInfo(QString::fromWCharArray(path, size)).completeBaseName().toLower();
    CloseHandle(process);
  }
  return name;
}

bool open(const wchar_t* link) { return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", link, nullptr, nullptr, SW_SHOWNOACTIVATE)) > 32; }

void notify(const QString& title, const QString& body, const QStringList& actions = {}) {
  launchDetached(QStringList{QStringLiteral("omarchy-notification-send"), QStringLiteral("--sticky"), title, body} + actions);
}

void offer() {
  notify(QStringLiteral("Dictation needs an app"), QStringLiteral("No dictation app that Winakase knows is installed. Windows' own voice typing works without one."),
         {QStringLiteral("--action"), QStringLiteral("Wispr Flow"), QStringLiteral("omarchy-default-dictation"), QStringLiteral("wispr-flow"),
          QStringLiteral("--action"), QStringLiteral("Superwhisper"), QStringLiteral("omarchy-default-dictation"), QStringLiteral("superwhisper"),
          QStringLiteral("--action"), QStringLiteral("Handy (free)"), QStringLiteral("omarchy-default-dictation"), QStringLiteral("handy"),
          QStringLiteral("--action"), QStringLiteral("Windows' own"), QStringLiteral("omarchy-default-dictation"), QStringLiteral("windows")});
}

bool press(const QString& id, bool starting) {
  auto* hotkeys = wm::Hotkeys::instance();
  if (id == QLatin1String("windows")) {
    if (hotkeys) hotkeys->voiceTyping(); // the same key ends it
    return hotkeys;
  }
  const App* app = find(id);
  if (!app) return false;
  const QString own = defaults("dictation-keys");
  if (own.isEmpty() && app->start) return open(starting ? app->start : app->stop);
  if (own.isEmpty() && app->switches) return QProcess::startDetached(handyProgram(), {QLatin1String(app->switches)});
  const QList<DWORD> keys = keysOf(own.isEmpty() ? QString::fromLatin1(app->keys) : own);
  if (keys.isEmpty()) {
    notify(QStringLiteral("%1 needs its shortcut").arg(QLatin1String(app->name)),
           QStringLiteral("It can only be started by its own shortcut. Write the one that starts and stops it, such as CTRL + ALT + D, to ~/.config/winakase/defaults/dictation-keys."));
    return false;
  }
  if (hotkeys) hotkeys->tap(keys);
  return hotkeys;
}

bool start(const QString& id) { return press(id, true); }
bool stop(const QString& id) { return press(id, false); }

// Speaks into the agent's console: once its window has the focus.
void talkToAgent(const QString& id, int tries) {
  auto* wm = wm::WindowManager::instance();
  if (!wm || !wm->consoleShown()) return; // closed again meanwhile
  if (!wm->consoleFocused()) {
    if (tries > 0) QTimer::singleShot(250, qApp, [id, tries] { talkToAgent(id, tries - 1); });
    return;
  }
  QTimer::singleShot(400, qApp, [id] { start(id); });
}

} // namespace

bool installed(const QString& id) {
  if (id == QLatin1String("windows")) return true;
  const App* app = find(id);
  if (!app) return false;
  if (app->scheme) {
    wchar_t path[1024];
    DWORD size = DWORD(std::size(path));
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_EXECUTABLE, app->scheme, L"open", path, &size)) && QFileInfo::exists(QString::fromWCharArray(path))) return true;
  }
  if (app->switches) return !handyProgram().isEmpty();
  if (!app->listed || app->start) return false; // without its links there is no way in
  static QStringList names;
  static QDeadlineTimer fresh(0);
  if (fresh.hasExpired()) {
    names = installedPrograms();
    fresh.setRemainingTime(30000);
  }
  return !names.filter(QRegularExpression(QLatin1String(app->listed), QRegularExpression::CaseInsensitiveOption)).isEmpty();
}

QString current() {
  if (const QString chosen = defaults("dictation"); installed(chosen)) return chosen;
  for (const App& app : kApps)
    if (installed(QLatin1String(app.id))) return QLatin1String(app.id);
  return {};
}

bool recording(const QString& id) {
  const App* app = find(id);
  if (!app) return false;
  bool found = false;
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  IMMDeviceEnumerator* enumerator = nullptr;
  IMMDeviceCollection* devices = nullptr;
  UINT count = 0;
  if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) &&
      SUCCEEDED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &devices)))
    devices->GetCount(&count);
  for (UINT d = 0; d < count && !found; d++) {
    IMMDevice* device = nullptr;
    IAudioSessionManager2* manager = nullptr;
    IAudioSessionEnumerator* sessions = nullptr;
    int n = 0;
    if (SUCCEEDED(devices->Item(d, &device)) && SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) &&
        SUCCEEDED(manager->GetSessionEnumerator(&sessions)))
      sessions->GetCount(&n);
    for (int i = 0; i < n && !found; i++) {
      IAudioSessionControl* control = nullptr;
      IAudioSessionControl2* control2 = nullptr;
      if (FAILED(sessions->GetSession(i, &control))) continue;
      AudioSessionState state = AudioSessionStateInactive;
      DWORD pid = 0;
      if (SUCCEEDED(control->GetState(&state)) && state == AudioSessionStateActive && SUCCEEDED(control->QueryInterface(IID_PPV_ARGS(&control2))) &&
          SUCCEEDED(control2->GetProcessId(&pid)))
        found = programOf(pid).startsWith(QLatin1String(app->program));
      if (control2) control2->Release();
      control->Release();
    }
    if (sessions) sessions->Release();
    if (manager) manager->Release();
    if (device) device->Release();
  }
  if (devices) devices->Release();
  if (enumerator) enumerator->Release();
  if (SUCCEEDED(com)) CoUninitialize();
  return found;
}

bool run(const QString& name, const QStringList& arguments, int& exitCode, QByteArray& out, QByteArray& err) {
  const bool voice = name == QLatin1String("omarchy-voice");
  if (!voice && name != QLatin1String("omarchy-dictation")) return false;
  const QString verb = arguments.value(0), app = current();
  if (verb == QLatin1String("apps")) {
    for (const App& known : kApps) out += QByteArray(known.id) + (installed(QLatin1String(known.id)) ? "\tinstalled" : "\t-") + (app == QLatin1String(known.id) ? "\tused" : "") + '\n';
    return true;
  }
  if (verb == QLatin1String("status")) {
    const bool active = recording(app);
    if (arguments.contains(QStringLiteral("--json"))) out = QByteArray("{\"active\":") + (active ? "true" : "false") + ",\"phase\":\"" + (active ? "listening" : "idle") + "\"}\n";
    else out = (app.isEmpty() ? QByteArray("no dictation app") : app.toUtf8()) + (active ? ": recording\n" : ": idle\n");
    return true;
  }
  if (verb != QLatin1String("start") && verb != QLatin1String("stop") && verb != QLatin1String("toggle")) {
    err = voice ? "winakase voice does start, stop, toggle and status: it speaks to your default agent. The agent doesn't speak back yet.\n"
                : "Usage: omarchy dictation <start|stop|toggle|status|apps>\n";
    exitCode = 1;
    return true;
  }
  if (app.isEmpty()) {
    if (verb == QLatin1String("stop")) return true;
    offer();
    exitCode = 1;
    return true;
  }
  const bool ends = verb == QLatin1String("stop") || (verb == QLatin1String("toggle") && recording(app));
  if (ends) {
    exitCode = stop(app) ? 0 : 1;
    return true;
  }
  if (!voice) {
    exitCode = start(app) ? 0 : 1;
    return true;
  }
  auto* wm = wm::WindowManager::instance();
  if (!wm) return false;
  if (!wm->consoleShown()) wm->toggleSpecial(QStringLiteral("qconsole")); // empty, it gets the default agent
  talkToAgent(app, 80);
  return true;
}

} // namespace winakase::qs::dictation
