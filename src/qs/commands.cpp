#include "../own_commands.h"

#include "commands.h"

#include "plugins.h"
#include "../paths.h"

#include "battery.h"
#include "bluetooth.h"
#include "arrange.h"
#include "dictation.h"
#include "menustate.h"
#include "qr.h"
#include "display.h"
#include "power.h"
#include "themeapps.h"
#include "../stage.h"
#include "fonts.h"
#include "notifications.h"
#include "audio.h"
#include "capture.h"
#include "keyboard.h"
#include "timers.h"
#include <QDateTime>
#include <QImageReader>

#include "hyprland.h"
#include "apps.h"
#include "io.h"
#include "wm/wm.h"
#include "wm/hotkeys.h"
#include "screensaver.h"
#include "log.h"
#include "accountpath.h"
#include "webcam.h"

#include <QCoreApplication>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QDir>
#include <QTimer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QFileInfo>
#include <QTimeZone>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>

#include <functional>

#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <appmodel.h>
#include <QHash>
#include <QStandardPaths>
#include <QSettings>
#include <QWinEventNotifier>

namespace winakase::qs {
namespace {

QString gBinDir;
QSet<QString> gRuns; // Omarchy's scripts that run as they are
IpcCall gIpcCall;

bool omarchyShell(QStringList args, BuiltinResult& result) {
  bool quiet = false;
  if (args.value(0) == QLatin1String("-q")) {
    quiet = true;
    args.removeFirst();
  }
  if (args.size() < 2 || !gIpcCall) {
    result.exitCode = quiet ? 0 : 1;
    if (!quiet) result.err = "omarchy-shell is not running\n";
    return true;
  }
  // As the script does: summon / toggle without a payload get an empty one.
  if (args[0] == QLatin1String("shell") && (args[1] == QLatin1String("summon") || args[1] == QLatin1String("toggle")) && args.size() == 3)
    args << QStringLiteral("{}");
  QString output;
  const bool ran = gIpcCall(args[0], args[1], args.mid(2), &output);
  if (ran) {
    result.out = output.toUtf8();
    if (!output.isEmpty() && !output.endsWith(QLatin1Char('\n'))) result.out += '\n';
  } else {
    result.exitCode = quiet ? 0 : 1;
    if (!quiet) result.err = QStringLiteral("omarchy-shell: no %1 %2\n").arg(args[0], args[1]).toUtf8();
    qInfo("omarchy-shell: nothing answers %s %s", qPrintable(args[0]), qPrintable(args[1]));
  }
  return true;
}

QString programName(const QStringList& command) {
  return command.isEmpty() ? QString() : command.first().section(QLatin1Char('/'), -1);
}

// Omarchy's shell/services/scan-plugins (Perl), in-process: no Perl to install. Same
// framing, so PluginRegistry.qml reads it as it would the script's output:
//   ===<kind>::<line-count>::<absolute-source-dir>===
//   <exact manifest lines>
//   === EOM ===
void emitManifest(const char* kind, const QString& manifest, QByteArray& out) {
  QFile f(manifest);
  const QFileInfo info(manifest);
  if (!info.isFile() || info.isSymLink() || !f.open(QIODevice::ReadOnly)) return;
  const QString sub = posixPath(info.absolutePath()); // as PluginRegistry compares it: /C:/...
  if (sub.contains(QLatin1Char('\n'))) return;
  QByteArray raw = f.readAll();
  // As bash's mapfile -t: no lines for an empty file, no extra one for a final newline.
  QList<QByteArray> lines;
  if (!raw.isEmpty()) {
    if (raw.endsWith('\n')) raw.chop(1);
    lines = raw.split('\n');
  }
  out += "===" + QByteArray(kind) + "::" + QByteArray::number(lines.size()) + "::" + sub.toUtf8() + "===\n";
  for (const QByteArray& line : std::as_const(lines)) out += line + '\n';
  out += "=== EOM ===\n";
}

bool scanPlugins(const QStringList& args, BuiltinResult& result) {
  const auto isManifest = [](const QString& name) { return name == QLatin1String("manifest.json") || name.endsWith(QLatin1String(".manifest.json")); };
  const auto entries = [](const QString& dir, QDir::Filters filter) {
    return QDir(dir).entryInfoList(filter | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
  };
  // First party: manifests one or two folders down (plugins/<id>/ or plugins/<group>/<id>/).
  QStringList found;
  const QString firstParty = nativePath(args.value(0));
  if (!firstParty.isEmpty() && QFileInfo(firstParty).isDir()) {
    for (const QFileInfo& e1 : entries(firstParty, QDir::Dirs)) {
      if (e1.isSymLink() || e1.isJunction()) continue;
      for (const QFileInfo& e2 : entries(e1.absoluteFilePath(), QDir::Dirs | QDir::Files)) {
        if (e2.isSymLink()) continue;
        if (e2.isFile() && isManifest(e2.fileName())) {
          found << e2.absoluteFilePath();
        } else if (e2.isDir() && !e2.isJunction()) {
          for (const QFileInfo& e3 : entries(e2.absoluteFilePath(), QDir::Files))
            if (!e3.isSymLink() && isManifest(e3.fileName())) found << e3.absoluteFilePath();
        }
      }
    }
  }
  std::sort(found.begin(), found.end());
  for (const QString& m : std::as_const(found)) emitManifest("firstparty", m, result.out);
  // Third party: <dir>/<id>/manifest.json, hidden folders skipped.
  const QString thirdParty = nativePath(args.value(1));
  if (!thirdParty.isEmpty() && QFileInfo(thirdParty).isDir()) {
    for (const QFileInfo& sub : entries(thirdParty, QDir::Dirs)) {
      if (sub.fileName().startsWith(QLatin1Char('.'))) continue;
      const QString manifest = sub.absoluteFilePath() + QStringLiteral("/manifest.json");
      if (QFileInfo(manifest).isFile()) emitManifest("thirdparty", manifest, result.out);
    }
  }
  return true;
}

// `hyprctl getoption` values for what winakase-wm actually does.
QByteArray optionJson(const QString& option) {
  const auto* wm = wm::WindowManager::instance();
  if (option == QLatin1String("decoration:rounding")) return !wm || wm->roundedCorners() ? R"({"option":"decoration:rounding","int":8,"set":true})" : R"({"option":"decoration:rounding","int":0,"set":true})";
  if (option == QLatin1String("general:gaps_out")) return R"({"option":"general:gaps_out","custom":"0 0 0 0","set":true})";
  if (option == QLatin1String("animations:enabled")) return !wm || wm->animationsOn() ? R"({"option":"animations:enabled","int":1,"bool":true,"set":true})" : R"({"option":"animations:enabled","int":0,"bool":false,"set":true})";
  return {};
}

bool hyprctl(QStringList args, BuiltinResult& result) {
  auto* hypr = Hyprland::instance();
  if (!hypr) return false;
  bool json = false;
  bool batch = false;
  QStringList rest;
  for (const auto& a : args) {
    if (a == QLatin1String("-j")) json = true;
    else if (a == QLatin1String("--batch")) batch = true;
    else rest << a;
  }
  if (rest.value(0) == QLatin1String("--instance") || rest.value(0) == QLatin1String("-i")) rest.remove(0, qMin(2, int(rest.size())));
  if (rest.isEmpty()) return false;

  if (batch) {
    QByteArrayList chunks;
    for (const QString& part : rest.join(QLatin1Char(' ')).split(QLatin1Char(';'))) {
      const QStringList words = part.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
      if (words.value(0) == QLatin1String("dispatch")) {
        const bool ok = hypr->dispatch(part.trimmed().mid(8).trimmed());
        chunks << (ok ? "ok" : "not supported");
        if (!ok) result.exitCode = 1;
        continue;
      }
      if (words.size() == 2 && words[0] == QLatin1String("getoption")) chunks << optionJson(words[1]);
      else if (words.size() == 1) chunks << hypr->json(words[0]);
    }
    result.out = chunks.join("\n\n") + '\n';
    return true;
  }
  const QString verb = rest.takeFirst();
  if (verb == QLatin1String("version")) {
    const QString version = paths().version;
    result.out = json ? QStringLiteral("{\"tag\":\"v0.55.0\",\"version\":\"0.55.0\",\"branch\":\"winakase %1\"}\n").arg(version).toUtf8()
                      : QStringLiteral("Hyprland 0.55.0, as Winakase %1 answers for it on Windows\n").arg(version).toUtf8();
    return true;
  }
  if (verb == QLatin1String("cursorpos")) {
    POINT at{};
    GetCursorPos(&at);
    result.out = (json ? QStringLiteral("{\"x\":%1,\"y\":%2}\n") : QStringLiteral("%1, %2\n")).arg(at.x).arg(at.y).toUtf8();
    return true;
  }
  if (verb == QLatin1String("configerrors")) {
    result.out = json ? "[]\n" : "\n";
    return true;
  }
  if (verb == QLatin1String("layers")) {
    result.out = "{}\n";
    return true;
  }
  if (verb == QLatin1String("binds")) {
    static const QHash<QString, int> bits{{QStringLiteral("SHIFT"), 1}, {QStringLiteral("CTRL"), 4}, {QStringLiteral("ALT"), 8}, {QStringLiteral("SUPER"), 64}};
    QJsonArray binds;
    const QStringList records = wm::Hotkeys::instance() ? wm::Hotkeys::instance()->records() : QStringList();
    for (const QString& record : records) {
      const QStringList fields = record.section(QLatin1Char('\t'), 0, 0).split(QChar(0x2192)); // "SUPER + 1   -> Switch to workspace 1"
      QStringList keys = fields.value(0).trimmed().split(QStringLiteral(" + "));
      const QString key = keys.isEmpty() ? QString() : keys.takeLast().trimmed();
      int mask = 0;
      for (const QString& mod : keys) mask |= bits.value(mod.trimmed().toUpper());
      binds << QJsonObject{{QStringLiteral("modmask"), mask}, {QStringLiteral("key"), key}, {QStringLiteral("description"), fields.value(1).trimmed()}, {QStringLiteral("has_description"), true},
                           {QStringLiteral("dispatcher"), QStringLiteral("winakase")}, {QStringLiteral("arg"), QString()}, {QStringLiteral("submap"), QString()}};
    }
    result.out = QJsonDocument(binds).toJson(QJsonDocument::Compact) + '\n';
    return true;
  }
  if (verb == QLatin1String("dispatch") || verb == QLatin1String("eval")) {
    const bool ok = hypr->dispatch(rest.join(QLatin1Char(' ')));
    result.out = ok ? "ok\n" : "";
    result.exitCode = ok ? 0 : 1;
    return true;
  }
  if (verb == QLatin1String("reload")) {
    if (auto* wm = wm::WindowManager::instance()) wm->reloadConfig();
    result.out = "ok\n";
    return true;
  }
  if (verb == QLatin1String("hyprsunset")) { // temperature [kelvin] | identity
    bool number = true;
    const int kelvin = rest.value(0) == QLatin1String("identity") ? 6500 : rest.value(1).toInt(&number);
    if (rest.value(0) == QLatin1String("temperature") && rest.size() == 1) result.out = QByteArray::number(display::temperature()) + '\n';
    else if (number && display::setTemperature(kelvin)) result.out = "ok\n";
    else result.exitCode = 1;
    return true;
  }
  if (verb == QLatin1String("switchxkblayout")) { // [--] <keyboard> <next|prev|index>
    rest.removeAll(QStringLiteral("--"));
    const bool ok = rest.size() == 2 && keyboard::switchTo(rest[1]);
    result.out = ok ? "ok\n" : "";
    if (!ok) result.err = "layout idx out of range or no window to type in\n";
    result.exitCode = ok ? 0 : 1;
    return true;
  }
  if (verb == QLatin1String("getoption") && !rest.isEmpty()) {
    result.out = optionJson(rest.first()) + '\n';
    return true;
  }
  const QByteArray out = hypr->json(verb);
  if (out.isEmpty()) {
    result.err = "winakase: hyprctl " + verb.toUtf8() + " is not supported\n";
    result.exitCode = 1;
    return true;
  }
  result.out = out + '\n';
  return true;
}

// The `find` subset Omarchy's QML uses to list files:
//   find <dir> [-maxdepth N] [-mindepth N] [-type f|d] [-name GLOB] [-printf FMT]
// FMT understands %f (name), %p (path as given), \n and \0. Paths are POSIX-shaped.
bool find(const QStringList& args, BuiltinResult& result) {
  if (args.isEmpty() || args.first().startsWith(QLatin1Char('-'))) return false;
  const QString root = args.first();
  int maxDepth = 1 << 20, minDepth = 0;
  QString type, glob, format = QStringLiteral("%p\\n");
  for (int i = 1; i < args.size(); i++) {
    const QString& a = args[i];
    const QString next = i + 1 < args.size() ? args[i + 1] : QString();
    if (a == QLatin1String("-maxdepth")) maxDepth = next.toInt(), i++;
    else if (a == QLatin1String("-mindepth")) minDepth = next.toInt(), i++;
    else if (a == QLatin1String("-type")) type = next, i++;
    else if (a == QLatin1String("-name")) glob = next, i++;
    else if (a == QLatin1String("-printf")) format = next, i++;
    else return false; // anything else: not ours to fake
  }
  const QString nativeRoot = nativePath(root);
  if (!QFileInfo(nativeRoot).isDir()) {
    result.err = "find: '" + root.toUtf8() + "': No such file or directory\n";
    result.exitCode = 1;
    return true;
  }
  const QRegularExpression match(glob.isEmpty() ? QStringLiteral(".*")
                                                 : QRegularExpression::wildcardToRegularExpression(glob));
  QByteArray out;
  std::function<void(const QString&, const QString&, int)> walk = [&](const QString& dir, const QString& shown, int depth) {
    if (depth > maxDepth) return;
    const auto entries = QDir(dir).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo& e : entries) {
      const QString path = shown + QLatin1Char('/') + e.fileName();
      const bool typeOk = type.isEmpty() || (type == QLatin1String("f") && e.isFile()) || (type == QLatin1String("d") && e.isDir());
      if (depth >= minDepth && typeOk && match.match(e.fileName()).hasMatch()) {
        QString line = format;
        line.replace(QLatin1String("%f"), e.fileName()).replace(QLatin1String("%p"), path);
        line.replace(QLatin1String("\\n"), QLatin1String("\n")).replace(QLatin1String("\\0"), QString(QChar(0)));
        out += line.toUtf8();
      }
      if (e.isDir() && !e.isSymLink() && depth < maxDepth) walk(e.absoluteFilePath(), path, depth + 1);
    }
  };
  walk(nativeRoot, root.endsWith(QLatin1Char('/')) ? root.chopped(1) : root, 1);
  result.out = out;
  return true;
}

} // namespace

QStringList installedPrograms() {
  QStringList names;
  const QString key = QStringLiteral("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
  const struct {
    const char* root;
    QSettings::Format format;
  } hives[] = {{"HKEY_LOCAL_MACHINE\\", QSettings::Registry64Format},
               {"HKEY_LOCAL_MACHINE\\", QSettings::Registry32Format},
               {"HKEY_CURRENT_USER\\", QSettings::Registry64Format}};
  for (const auto& hive : hives) {
    QSettings reg(QString::fromLatin1(hive.root) + key, hive.format);
    for (const QString& group : reg.childGroups()) {
      const QString name = reg.value(group + QStringLiteral("/DisplayName")).toString();
      if (!name.isEmpty()) names << name;
    }
  }
  return names;
}

namespace {

// ---------------------------------------------------------------- menu guards
//
// Omarchy's menu batches every row's when / checked / disabled condition into one bash
// script, a line per condition:
//   if { <condition>; } >/dev/null 2>&1; then echo <id>:<w|c|d>:1; else echo <id>:<w|c|d>:0; fi
// Winakase's menu (windows/overlay/default/omarchy/omarchy-menu.jsonc) writes its
// conditions in a small vocabulary answered here from what Windows knows:
//   winakase-installed '<regex>'   a program in Apps & features (Uninstall keys) by name
//   winakase-has <program>         a program on PATH or in App Paths
//   winakase-file '<path>'         a file or folder, %LOCALAPPDATA% and the like in it
//   winakase-appx <family>         an app package, the Store's among them
//   winakase-has-wallpapers        Omarchy's, downloaded
//   winakase-dns <provider>        the DNS servers, as omarchy-dns names them
//   winakase-updates on|ask|off    whether its own new versions install by themselves
//   winakase-pkg-manager <name>    winget, scoop or choco is there
//   winakase-can hibernate|sleep   the power state is available
//   winakase-default <kind> <name> the default browser or editor is <name>, as
//                                  omarchy-default-browser and -editor print it
//   true / false, `!`, `&&` and `||`
// and the conditions of Omarchy's own rows that menustate.cpp knows.
// A condition outside it gets no answer line: its row shows, unchecked.

bool hasProgram(const QString& name) {
  if (!QStandardPaths::findExecutable(name).isEmpty()) return true;
  const QString exe = name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) ? name : name + QStringLiteral(".exe");
  for (const char* root : {"HKEY_LOCAL_MACHINE", "HKEY_CURRENT_USER"}) {
    QSettings reg(QString::fromLatin1(root) + QStringLiteral("\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe,
                  QSettings::NativeFormat);
    if (!reg.value(QStringLiteral("Default")).toString().isEmpty()) return true;
  }
  return false;
}

// What omarchy-default-browser or -editor would print: Omarchy's file in the shell's
// HOME, else for the browser the one Windows opens web links with, for the editor Plain.
QString currentDefault(const QString& kind) {
  QFile file(nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.local/state/omarchy/defaults/") + kind);
  QString value;
  if (file.open(QIODevice::ReadOnly)) value = QString::fromUtf8(file.readLine()).trimmed();
  if (kind == QLatin1String("editor")) {
    if (value == QLatin1String("sublime_text")) value = QStringLiteral("subl");
    return value.isEmpty() ? QStringLiteral("plain") : value;
  }
  if (value.isEmpty() && kind == QLatin1String("terminal")) return QStringLiteral("wt");
  if (!value.isEmpty() || kind != QLatin1String("browser")) return value;
  // Windows' own answer for https (Windows 11 keeps it in UserChoiceLatest, and the old
  // UserChoice key can be stale).
  wchar_t buffer[256];
  DWORD size = 256;
  const QString progId = SUCCEEDED(AssocQueryStringW(0, ASSOCSTR_PROGID, L"https", L"open", buffer, &size))
                             ? QString::fromWCharArray(buffer) : QString();
  static const QList<QPair<const char*, const char*>> browsers{{"ChromeHTML", "chrome"}, {"MSEdge", "edge"}, {"Firefox", "firefox"},
                                                               {"Brave", "brave"}, {"Zen", "zen"}, {"Chromium", "chromium"}};
  for (const auto& [prefix, name] : browsers)
    if (progId.startsWith(QLatin1String(prefix), Qt::CaseInsensitive)) return QString::fromLatin1(name);
  return {};
}

// A program's path: on PATH, else registered in App Paths (where browsers are).
QString programPath(const QString& name) {
  const QString onPath = QStandardPaths::findExecutable(name);
  if (!onPath.isEmpty()) return onPath;
  const QString exe = name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) ? name : name + QStringLiteral(".exe");
  for (const char* root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
    QSettings reg(QString::fromLatin1(root) + QStringLiteral("\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe,
                  QSettings::NativeFormat);
    QString path = reg.value(QStringLiteral("Default")).toString();
    path.remove(QLatin1Char('"'));
    if (!path.isEmpty() && QFileInfo::exists(path)) return path;
  }
  return {};
}

// The user's own environment, for their programs: as winakase-user-env.ps1, their HOME
// if they had one and none of the shell's sandbox or Omarchy plumbing.
QProcessEnvironment userEnvironment() {
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  const QString home = env.value(QStringLiteral("WINAKASE_USER_HOME"));
  if (home.isEmpty()) env.remove(QStringLiteral("HOME"));
  else env.insert(QStringLiteral("HOME"), home);
  for (const char* name : {"WINAKASE_USER_HOME", "XDG_RUNTIME_DIR", "XDG_STATE_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME",
                           "OMARCHY_PATH", "OMARCHY_SESSION_ID", "OMARCHY_STARTUP_NO_INTRO", "QT_QUICK_CONTROLS_STYLE", "WINAKASE_WM_FILTER",
                           "WINAKASE_SELFTEST", "LC_MEASUREMENT"})
    env.remove(QString::fromLatin1(name));
  return env;
}

// omarchy-launch-browser [--private] [url]: a new window of the browser chosen in
// Setup > Defaults, else of the one Windows opens web links with (asked of Windows, which
// knows where its version keeps the choice).
// Windows' power modes as Omarchy's profiles, and the one question the shell asks the bus.
bool powerProfiles(const QString& name, const QStringList& args, BuiltinResult& result) {
  auto* profiles = PowerProfiles::instance();
  const QStringList names = PowerProfiles::names();
  if (name == QLatin1String("busctl")) {
    if (args.value(args.size() - 1) != QLatin1String("ActiveProfile")) return false;
    if (!profiles || !profiles->supported()) result.exitCode = 1;
    else result.out = "{\"type\":\"s\",\"data\":\"" + names[profiles->profile()].toUtf8() + "\"}\n";
    return true;
  }
  if (name == QLatin1String("omarchy-powerprofiles-list")) {
    if (profiles && profiles->supported())
      for (qsizetype i = 0; i < names.size(); i++)
        result.out += names[i].toUtf8() + (args.isEmpty() ? "" : i == profiles->profile() ? "\t1" : "\t0") + '\n';
    return true;
  }
  if (name != QLatin1String("omarchy-powerprofiles-set")) return false;
  const QString source = args.value(0, QStringLiteral("autodetect")), wanted = args.value(1);
  if (args.size() > 2 || !QStringList{QStringLiteral("autodetect"), QStringLiteral("ac"), QStringLiteral("battery")}.contains(source)) {
    result.err = "Usage: omarchy-powerprofiles-set [autodetect|ac|battery] [power-saver|balanced|performance]\n";
    result.exitCode = 1;
    return true;
  }
  if (wanted.isEmpty()) return true; // the charger came or went: Windows has switched already
  if (!profiles || !profiles->supported() || !names.contains(wanted)) {
    result.err = "Power profile is not available: " + wanted.toUtf8() + "\n";
    result.exitCode = 1;
  } else if (!profiles->set(int(names.indexOf(wanted)), source)) result.exitCode = 1;
  return true;
}

// omarchy-audio-output-volume raise|lower|mute-toggle|+N|-N, with its OSD.
bool outputVolume(QString action, BuiltinResult& result) {
  auto* node = Pipewire::instance() ? qobject_cast<PwNode*>(Pipewire::instance()->defaultSink()) : nullptr;
  auto* audio = node ? qobject_cast<PwNodeAudio*>(node->audio) : nullptr;
  if (action == QLatin1String("raise")) action = QStringLiteral("+5");
  else if (action == QLatin1String("lower")) action = QStringLiteral("-5");
  static const QRegularExpression step(QStringLiteral("^[+-]\\d{1,3}$"));
  const bool toggle = action == QLatin1String("mute-toggle");
  if (!toggle && !step.match(action).hasMatch()) result.err = "Usage: omarchy-audio-output-volume <raise|lower|mute-toggle|+N|-N>\n";
  else if (!audio) result.err = "No sound output found.\n";
  if (!result.err.isEmpty()) {
    result.exitCode = 1;
    return true;
  }
  int percent = qRound(audio->volume() * 100);
  bool muted = false;
  if (toggle) {
    muted = !audio->muted();
    audio->setMuted(muted);
  } else {
    percent = qBound(0, percent + action.toInt(), 100);
    audio->setVolume(percent / 100.0);
    audio->setMuted(false);
  }
  const QJsonObject osd{{QStringLiteral("icon"), muted || percent == 0 ? QStringLiteral("volume-muted") : QStringLiteral("volume-high")},
                        {QStringLiteral("message"), QString()}, {QStringLiteral("value"), QString::number(percent)},
                        {QStringLiteral("progressText"), QStringLiteral("%1%").arg(percent)}, {QStringLiteral("max"), QStringLiteral("100")},
                        {QStringLiteral("duration"), QString()}};
  return omarchyShell({QStringLiteral("-q"), QStringLiteral("osd"), QStringLiteral("show"), QString::fromUtf8(QJsonDocument(osd).toJson(QJsonDocument::Compact))}, result);
}

// omarchy-brightness-display [--no-osd] [--monitor <name>] [+5%|5%-|N%], and without a step
// the level it has.
bool screenBrightness(QStringList args, BuiltinResult& result) {
  bool quiet = false;
  auto* hypr = Hyprland::instance();
  const auto* focused = hypr ? qobject_cast<HyprMonitor*>(hypr->focusedMonitor()) : nullptr;
  QString screen = focused ? focused->name : QString();
  while (args.value(0).startsWith(QLatin1String("--"))) {
    const QString option = args.takeFirst();
    if (option == QLatin1String("--no-osd")) quiet = true;
    else if (option == QLatin1String("--monitor") && !args.isEmpty()) screen = args.takeFirst();
  }
  const int now = display::brightness(screen);
  static const QRegularExpression step(QStringLiteral(R"(^(\+?)(\d{1,3})%(-?)$)"));
  const auto m = step.match(args.value(0));
  if (now < 0 || (!args.isEmpty() && !m.hasMatch())) {
    result.err = now < 0 ? "This display has no brightness to set.\n" : "Usage: omarchy-brightness-display [--no-osd] [--monitor NAME] [+N%|N%-|N%]\n";
    result.exitCode = 1;
    return true;
  }
  if (args.isEmpty()) {
    display::readAgain();
    result.out = QByteArray::number(now) + '\n';
    return true;
  }
  int by = m.captured(2).toInt();
  const bool up = !m.captured(1).isEmpty(), down = !m.captured(3).isEmpty();
  if (by == 5 && (up ? now < 5 : down && now <= 5)) by = 1; // finer steps in the dark, as Omarchy's
  const int level = qBound(1, up ? now + by : down ? now - by : by, 100);
  display::setBrightness(screen, level);
  if (quiet) return true;
  const QJsonObject osd{{QStringLiteral("icon"), QStringLiteral("brightness")}, {QStringLiteral("message"), QString()}, {QStringLiteral("value"), QString::number(level)},
                        {QStringLiteral("progressText"), QStringLiteral("%1%").arg(level)}, {QStringLiteral("max"), QStringLiteral("100")}, {QStringLiteral("duration"), QString()}};
  return omarchyShell({QStringLiteral("-q"), QStringLiteral("osd"), QStringLiteral("show"), QString::fromUtf8(QJsonDocument(osd).toJson(QJsonDocument::Compact))}, result);
}

// omarchy-bluetooth [--json] <command> [--] [device], and the two scripts beneath it. What
// takes a while goes on after the answer; the panel shows how it went.
bool bluetooth(const QString& name, QStringList args, BuiltinResult& result) {
  auto* bt = Bluetooth::instance();
  const bool json = args.removeAll(QStringLiteral("--json")) > 0;
  const bool connectedOnly = args.removeAll(QStringLiteral("--connected")) > 0, pairedOnly = args.removeAll(QStringLiteral("--paired")) > 0;
  args.removeAll(QStringLiteral("--all"));
  args.removeAll(QStringLiteral("--"));
  const QString verb = args.value(0, QStringLiteral("status"));
  const auto* adapter = bt ? qobject_cast<BluetoothAdapter*>(bt->defaultAdapter()) : nullptr;
  const auto fail = [&](const QString& why) {
    result.err = why.toUtf8() + '\n';
    result.exitCode = 1;
    return true;
  };
  const auto describe = [](const BluetoothDevice* d) {
    return QJsonObject{{QStringLiteral("address"), d->address}, {QStringLiteral("name"), d->name}, {QStringLiteral("label"), d->name},
                       {QStringLiteral("connected"), d->connected()}, {QStringLiteral("paired"), d->paired()}, {QStringLiteral("trusted"), d->paired()},
                       {QStringLiteral("battery"), d->hasBattery() ? QJsonValue(d->percent) : QJsonValue()}};
  };
  if (!adapter && verb != QLatin1String("status")) return fail(QStringLiteral("No Bluetooth adapter found."));
  static const QSet<QString> onDevice{QStringLiteral("pair"), QStringLiteral("connect"), QStringLiteral("disconnect"), QStringLiteral("forget"), QStringLiteral("info")};
  if (verb == QLatin1String("on") || verb == QLatin1String("off") || (verb == QLatin1String("toggle") && name == QLatin1String("omarchy-bluetooth"))) {
    bt->setPower(verb == QLatin1String("on") || (verb == QLatin1String("toggle") && !adapter->on));
    return true;
  }
  if (onDevice.contains(verb)) {
    BluetoothDevice* device = bt->find(args.mid(1).join(QLatin1Char(' ')));
    if (!device) return fail(QStringLiteral("No such Bluetooth device: ") + args.mid(1).join(QLatin1Char(' ')));
    if (verb == QLatin1String("pair")) device->pair();
    else if (verb == QLatin1String("connect")) device->connect();
    else if (verb == QLatin1String("disconnect")) device->disconnect();
    else if (verb == QLatin1String("forget")) device->forget();
    else result.out = QJsonDocument(describe(device)).toJson(json ? QJsonDocument::Compact : QJsonDocument::Indented);
    return true;
  }
  QJsonArray devices;
  QString text;
  if (bt)
    for (const BluetoothDevice* d : bt->list()) {
      if ((connectedOnly && !d->connected()) || (pairedOnly && !d->paired()) || d->name.isEmpty()) continue;
      devices << describe(d);
      text += QStringLiteral("%1 %2 %3 %4 %5\n").arg(d->connected() ? QStringLiteral("*") : QStringLiteral(" "), d->name.left(28).leftJustified(28), d->address,
                                                     (d->hasBattery() ? QStringLiteral("%1%").arg(d->percent) : QString()).rightJustified(4),
                                                     d->connected() ? QStringLiteral("connected") : d->paired() ? QStringLiteral("paired") : QStringLiteral("nearby"));
    }
  if (verb == QLatin1String("scan")) { // `list` shows what it finds
    bt->scan(true);
    QTimer::singleShot(12000, bt, [bt] { bt->scan(false); });
    return true;
  }
  if (verb == QLatin1String("list")) {
    result.out = json ? QJsonDocument(devices).toJson(QJsonDocument::Compact) + '\n' : devices.isEmpty() ? QByteArray("No Bluetooth devices found.\n") : text.toUtf8();
    return true;
  }
  if (verb == QLatin1String("status")) {
    const QString power = !adapter ? QStringLiteral("unavailable") : adapter->on ? QStringLiteral("on") : QStringLiteral("off");
    QJsonArray connected;
    for (const QJsonValue& d : std::as_const(devices))
      if (d.toObject().value(QStringLiteral("connected")).toBool()) connected << d;
    if (json) result.out = QJsonDocument(QJsonObject{{QStringLiteral("power"), power}, {QStringLiteral("connected"), connected}}).toJson(QJsonDocument::Compact) + '\n';
    else {
      result.out = "Power:       " + power.toUtf8() + '\n';
      for (const QJsonValue& d : std::as_const(connected)) result.out += "Connected:   " + d.toObject().value(QStringLiteral("name")).toString().toUtf8() + '\n';
    }
    return true;
  }
  return fail(QStringLiteral("Usage: omarchy bluetooth [--json] <status|on|off|toggle|list|scan|info|pair|connect|disconnect|forget> [device]"));
}

// omarchy-toggle-nightlight [--status]
bool toggleNightlight(bool status, BuiltinResult& result) {
  const bool on = display::temperature() < 6000;
  if (status) {
    result.out = QStringLiteral("{\"enabled\":%1,\"temperature\":%2}\n").arg(on ? QStringLiteral("true") : QStringLiteral("false")).arg(display::temperature()).toUtf8();
    return true;
  }
  if (!display::setTemperature(on ? 6500 : 4000)) result.exitCode = 1;
  BuiltinResult told;
  omarchyShell({QStringLiteral("-q"), QStringLiteral("nightlight"), QStringLiteral("refresh")}, told);
  return true;
}

// omarchy-audio-output-switch: the next output becomes the default one, with its OSD.
bool switchOutput(BuiltinResult& result) {
  auto* pipewire = Pipewire::instance();
  PwNode* next = pipewire ? pipewire->nextSink() : nullptr;
  if (!next) {
    result.err = "No sound output found.\n";
    result.exitCode = 1;
    return true;
  }
  const QString name = next->description;
  auto* audio = qobject_cast<PwNodeAudio*>(next->audio);
  const int percent = !audio || audio->muted() ? 0 : qRound(audio->volume() * 100);
  if (next != pipewire->defaultSink()) pipewire->setDefaultSink(next);
  const char* icon = percent == 0 ? "volume-muted" : percent <= 33 ? "volume-low" : percent <= 66 ? "volume-medium" : "volume-high";
  const QJsonObject osd{{QStringLiteral("icon"), QLatin1String(icon)}, {QStringLiteral("message"), name}, {QStringLiteral("value"), QString()},
                        {QStringLiteral("progressText"), QString()}, {QStringLiteral("max"), QStringLiteral("100")}, {QStringLiteral("duration"), QString()}};
  return omarchyShell({QStringLiteral("-q"), QStringLiteral("osd"), QStringLiteral("show"), QString::fromUtf8(QJsonDocument(osd).toJson(QJsonDocument::Compact))}, result);
}

// What wpctl (windows/tools-bin) asks: get-volume <node>, set-mute <node> 1|0|toggle.
bool audioLevel(const QStringList& args, BuiltinResult& result) {
  auto* pipewire = Pipewire::instance();
  const bool source = args.value(1) == QLatin1String("@DEFAULT_AUDIO_SOURCE@");
  auto* node = pipewire && (source || args.value(1) == QLatin1String("@DEFAULT_AUDIO_SINK@"))
                   ? qobject_cast<PwNode*>(source ? pipewire->defaultSource() : pipewire->defaultSink()) : nullptr;
  auto* audio = node ? qobject_cast<PwNodeAudio*>(node->audio) : nullptr;
  if (!audio) {
    result.err = "Translate ID error: no such device\n";
    result.exitCode = 1;
  } else if (args[0] == QLatin1String("get-volume") && args.size() == 2) {
    result.out = "Volume: " + QByteArray::number(audio->volume(), 'f', 2) + (audio->muted() ? " [MUTED]\n" : "\n");
  } else if (args[0] == QLatin1String("set-mute") && args.size() == 3) {
    audio->setMuted(args[2] == QLatin1String("toggle") ? !audio->muted() : args[2] == QLatin1String("1"));
  } else {
    result.exitCode = 1;
  }
  return true;
}

// Behind pactl, wpctl and Omarchy's audio commands (windows/tools-bin): the devices by the
// names Quickshell.Services.Pipewire gives them.
bool audioDevices(const QStringList& args, BuiltinResult& result) {
  auto* pipewire = Pipewire::instance();
  const QString verb = args.value(0), which = args.value(1);
  QList<PwNode*> nodes;
  if (auto* list = pipewire ? qobject_cast<ObjectList*>(pipewire->nodes()) : nullptr)
    for (QObject* o : list->values())
      if (auto* node = qobject_cast<PwNode*>(o); node && !node->isStream) nodes << node;
  PwNode* node = nullptr;
  if (pipewire && (which == QLatin1String("sink") || which.endsWith(QLatin1String("SINK@")))) node = qobject_cast<PwNode*>(pipewire->defaultSink());
  else if (pipewire && (which == QLatin1String("source") || which.endsWith(QLatin1String("SOURCE@")))) node = qobject_cast<PwNode*>(pipewire->defaultSource());
  else
    for (PwNode* n : nodes)
      if (n->name == which || QString::number(n->id) == which) node = n;
  if (verb == QLatin1String("list")) { // sinks|sources: id, name, description
    for (PwNode* n : nodes)
      if (n->isSink == (which != QLatin1String("sources"))) result.out += (QString::number(n->id) + QLatin1Char('\t') + n->name + QLatin1Char('\t') + n->description + QLatin1Char('\n')).toUtf8();
    return true;
  }
  auto* audio = node ? qobject_cast<PwNodeAudio*>(node->audio) : nullptr;
  if (!node) {
    result.err = "No such sound device.\n";
    result.exitCode = 1;
  } else if (verb == QLatin1String("name")) {
    result.out = node->name.toUtf8() + '\n';
  } else if (verb == QLatin1String("set-default")) {
    node->isSink ? pipewire->setDefaultSink(node) : pipewire->setDefaultSource(node);
  } else if (!audio) {
    result.err = "The device has no volume.\n";
    result.exitCode = 1;
  } else if (verb == QLatin1String("volume")) { // percent, muted
    result.out = QByteArray::number(qRound(audio->volume() * 100)) + (audio->muted() ? " 1\n" : " 0\n");
  } else if (verb == QLatin1String("set-volume")) { // 40% 0.4 +5% 5%- 
    static const QRegularExpression amount(QStringLiteral("^([+-]?)(\\d+(?:\\.\\d+)?)(%?)([+-]?)$"));
    const auto m = amount.match(args.value(2));
    if (!m.hasMatch()) {
      result.exitCode = 2;
      return true;
    }
    const double value = m.captured(2).toDouble() / (m.captured(3).isEmpty() ? 1 : 100);
    const QString sign = m.captured(1) + m.captured(4);
    audio->setVolume(qBound(0.0, sign.isEmpty() ? value : audio->volume() + (sign == QLatin1String("-") ? -value : value), 1.0));
  } else if (verb == QLatin1String("set-mute")) {
    audio->setMuted(args.value(2) == QLatin1String("toggle") ? !audio->muted() : args.value(2) == QLatin1String("1") || args.value(2) == QLatin1String("yes"));
  } else {
    result.exitCode = 2;
  }
  return true;
}

bool launchBrowser(const QStringList& args, BuiltinResult& result, bool webApp = false) {
  QStringList rest = args;
  if (webApp && rest.isEmpty()) {
    result.err = "Usage: omarchy-launch-webapp <url>\n";
    result.exitCode = 1;
    return true;
  }
  const bool privately = rest.removeAll(QStringLiteral("--private")) > 0;
  static const QHash<QString, QString> exes{{QStringLiteral("chrome"), QStringLiteral("chrome")}, {QStringLiteral("edge"), QStringLiteral("msedge")},
                                            {QStringLiteral("firefox"), QStringLiteral("firefox")}, {QStringLiteral("brave"), QStringLiteral("brave")},
                                            {QStringLiteral("zen"), QStringLiteral("zen")}, {QStringLiteral("chromium"), QStringLiteral("chromium")}};
  QFile file(nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.local/state/omarchy/defaults/browser"));
  QString exe;
  if (file.open(QIODevice::ReadOnly)) exe = programPath(exes.value(QString::fromUtf8(file.readLine()).trimmed()));
  if (exe.isEmpty()) {
    wchar_t buffer[MAX_PATH];
    DWORD size = MAX_PATH;
    if (SUCCEEDED(AssocQueryStringW(0, ASSOCSTR_EXECUTABLE, L"https", L"open", buffer, &size))) exe = QString::fromWCharArray(buffer);
  }
  if (exe.isEmpty()) {
    qWarning("omarchy-launch-browser: no browser found");
    result.exitCode = 1;
    return true;
  }
  QString name = QFileInfo(exe).completeBaseName().toLower();
  static const QSet<QString> chromium{QStringLiteral("chrome"), QStringLiteral("msedge"), QStringLiteral("brave"), QStringLiteral("chromium"), QStringLiteral("vivaldi"), QStringLiteral("opera")};
  if (webApp && !chromium.contains(name)) {
    exe = programPath(QStringLiteral("chrome"));
    if (exe.isEmpty()) exe = programPath(QStringLiteral("msedge"));
    if (exe.isEmpty()) {
      result.err = "omarchy-launch-webapp: web apps need a Chromium-based browser\n";
      result.exitCode = 1;
      return true;
    }
  }
  QStringList flags;
  if (webApp) flags << QStringLiteral("--app=") + rest.takeFirst();
  else if (name == QLatin1String("firefox") || name == QLatin1String("zen")) {
    flags << (privately ? QStringLiteral("-private-window") : QStringLiteral("-new-window"));
  } else {
    flags << QStringLiteral("--new-window"); // Chromium browsers, Edge among them
    if (privately) flags << (name == QLatin1String("msedge") ? QStringLiteral("--inprivate") : QStringLiteral("--incognito"));
  }
  QProcess process;
  process.setProgram(exe);
  process.setArguments(flags + rest);
  process.setProcessEnvironment(userEnvironment());
  process.setWorkingDirectory(QDir::homePath());
  result.exitCode = process.startDetached() ? 0 : 1;
  return true;
}

// One term: 1 true, 0 false, -1 outside the vocabulary.
int guardTerm(QString term, const QStringList& installed) {
  term = term.trimmed();
  bool negate = false;
  if (const int compared = menustate::comparison(term); compared >= 0) return compared;
  while (term.startsWith(QLatin1Char('!'))) {
    negate = !negate;
    term = term.mid(1).trimmed();
  }
  if (!term.contains(QLatin1Char('"'))) term.replace(QLatin1Char('\''), QLatin1Char('"')); // splitCommand knows only these
  const QStringList words = QProcess::splitCommand(term);
  if (words.isEmpty()) return -1;
  const QString cmd = words[0], arg = words.value(1);
  int value = menustate::test(words);
  if (value >= 0) return negate ? 1 - value : value;
  if (cmd == QLatin1String("true")) value = 1;
  else if (cmd == QLatin1String("false")) value = 0;
  else if (cmd == QLatin1String("winakase-installed") && !arg.isEmpty()) {
    const QRegularExpression re(arg, QRegularExpression::CaseInsensitiveOption);
    value = 0;
    for (const QString& name : installed) {
      if (re.match(name).hasMatch()) {
        value = 1;
        break;
      }
    }
  } else if (cmd == QLatin1String("winakase-has") && !arg.isEmpty()) {
    value = hasProgram(arg) ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-file") && !arg.isEmpty()) {
    wchar_t full[MAX_PATH] = {};
    value = ExpandEnvironmentStringsW(reinterpret_cast<const wchar_t*>(arg.utf16()), full, MAX_PATH) && QFileInfo::exists(QString::fromWCharArray(full)) ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-appx") && !arg.isEmpty()) {
    UINT32 count = 0, length = 0;
    value = GetPackagesByPackageFamily(reinterpret_cast<const wchar_t*>(arg.utf16()), &count, nullptr, &length, nullptr) == ERROR_INSUFFICIENT_BUFFER && count ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-pkg-manager") && !arg.isEmpty()) {
    value = hasProgram(arg) ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-default") && words.size() == 3) {
    value = currentDefault(arg) == words[2] ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-shortcut") && !arg.isEmpty()) { // web or tui, any of them or one by name
    const QDir folder(QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation) +
                      (arg == QLatin1String("web") ? QStringLiteral("/Winakase Web Apps") : QStringLiteral("/Winakase Terminal Apps")));
    value = words.size() > 2 ? QFileInfo::exists(folder.filePath(words[2] + QStringLiteral(".lnk"))) : !folder.entryList({QStringLiteral("*.lnk")}, QDir::Files).isEmpty();
  } else if (cmd == QLatin1String("winakase-has-wallpapers")) {
    value = QFileInfo::exists(qEnvironmentVariable("WINAKASE_WALLPAPERS") + QStringLiteral("/version")) ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-updates") && !arg.isEmpty()) { // its own: on, ask, off
    QFile file(paths().data + QStringLiteral("/updates/mode"));
    const QString mode = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readLine()).trimmed() : QStringLiteral("on");
    value = arg == mode ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-dns") && !arg.isEmpty()) {
    value = arg == QLatin1String(dnsProvider()) ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-themed") && themeapps::names().contains(arg)) {
    value = themeapps::included(arg) ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-agent") && !arg.isEmpty()) { // the default one, or how it works
    const auto line = [](const char* name) {
      QFile file(nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.config/omarchy/defaults/") + QLatin1String(name));
      return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readLine()).trimmed() : QString();
    };
    if (arg == QLatin1String("asks") || arg == QLatin1String("works-alone"))
      value = (line("agent-permissions") == QLatin1String("ask")) == (arg == QLatin1String("asks")) ? 1 : 0;
    else value = line("agent") == arg ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-can") && arg == QLatin1String("hibernate")) {
    QSettings power(QStringLiteral("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\Power"), QSettings::NativeFormat);
    value = power.value(QStringLiteral("HibernateEnabled")).toInt() == 1 ? 1 : 0;
  } else if (cmd == QLatin1String("winakase-can") && arg == QLatin1String("sleep")) {
    value = 1;
  }
  if (value < 0) return -1;
  return negate ? 1 - value : value;
}

bool menuGuards(const QStringList& command, BuiltinResult& result) {
  if (command.size() != 3 || programName(command) != QLatin1String("bash") || !command[2].contains(QLatin1String("__omarchy_groups")))
    return false;
  static const QRegularExpression line(
      QStringLiteral(R"re(if \{ (.*?); \} >/dev/null 2>&1; then echo (\S+):([wcd]):1; else echo \S+:[wcd]:0; fi)re"));
  QStringList installed;
  bool scanned = false;
  for (auto it = line.globalMatch(command[2]); it.hasNext();) {
    const auto m = it.next();
    const QString condition = m.captured(1);
    if (!scanned && condition.contains(QLatin1String("winakase-installed"))) {
      installed = installedPrograms();
      scanned = true;
    }
    int value = 0;
    for (const QString& alternative : condition.split(QStringLiteral("||"))) {
      int term = 1;
      for (const QString& each : alternative.split(QStringLiteral("&&"))) {
        const int one = guardTerm(each, installed);
        term = one < 0 || term < 0 ? -1 : term & one;
      }
      if (term < 0) {
        value = -1;
        break;
      }
      value |= term;
    }
    if (value < 0) continue;
    result.out += (m.captured(2) + QLatin1Char(':') + m.captured(3) + QLatin1Char(':') + QString::number(value) + QLatin1Char('\n')).toUtf8();
  }
  return true;
}

} // namespace

QStringList unwrapCommand(const QStringList& command) {
  QStringList argv = command;
  for (;;) {
    const QString name = programName(argv);
    if (name == QLatin1String("env")) {
      // env [-i] [-u NAME]... [NAME=value]... command...: the environment tweaks are
      // for Linux child processes (Qt platform theme, allocator); drop them.
      int i = 1;
      while (i < argv.size()) {
        const QString& a = argv[i];
        if (a == QLatin1String("-u") || a == QLatin1String("--unset")) i += 2;
        else if (a == QLatin1String("-i") || a == QLatin1String("-") || a.startsWith(QLatin1String("--unset="))) i++;
        else if (!a.startsWith(QLatin1Char('-')) && a.contains(QLatin1Char('='))) i++;
        else break;
      }
      if (i >= argv.size()) return argv;
      argv = argv.mid(i);
      continue;
    }
    if ((name == QLatin1String("bash") || name == QLatin1String("sh")) && argv.size() == 3 &&
        (argv[1] == QLatin1String("-c") || argv[1] == QLatin1String("-lc"))) {
      // bash -lc "<command line>": a plain line (no pipes, lists, redirections,
      // substitutions or quotes to interpret) is just its words.
      static const QRegularExpression shellSyntax(QStringLiteral(R"re([|&;<>()$`"'\\*?\[\]{}~#=\n])re"));
      const QString line = argv[2].trimmed();
      if (line.isEmpty() || line.contains(shellSyntax)) return argv;
      argv = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
      continue;
    }
    if ((name == QLatin1String("bash") || name == QLatin1String("sh")) && argv.size() >= 4 &&
        (argv[1] == QLatin1String("-c") || argv[1] == QLatin1String("-lc")) &&
        argv[2].trimmed() == QLatin1String("exec \"$@\"")) {
      // bash -lc 'exec "$@"' bash command...: a login shell that runs the rest verbatim.
      argv = argv.mid(4);
      if (argv.isEmpty()) return command;
      continue;
    }
    return argv;
  }
}


void setCommandRoot(const QString& windowsBinDir, const QString& commandDir) {
  gBinDir = windowsBinDir;
  gRuns.clear();
  if (QFile f(commandDir + QStringLiteral("/.runs")); f.open(QIODevice::ReadOnly | QIODevice::Text)) {
    const QStringList names = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    gRuns = QSet<QString>(names.begin(), names.end());
  }
}
void setIpcCall(IpcCall call) { gIpcCall = std::move(call); }

// readlink -f: the path with links followed; empty when it does not exist.
QString resolvedPath(const QString& posix) {
  const QFileInfo info(nativePath(posix));
  return info.exists() ? info.canonicalFilePath() : QString();
}

// stat -Lc '%y:%s:%i': only compared for changes, so any stable signature does.
QByteArray fileSignature(const QString& native) {
  const QFileInfo info(native);
  if (!info.exists()) return {};
  return QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + ':' + QByteArray::number(info.size()) + ":0";
}

// The background and lock plugins' small bash scripts around readlink, stat and magick.
bool backgroundScript(const QStringList& command, BuiltinResult& result) {
  if (programName(command) != QLatin1String("bash") || command.size() < 4 || command[1] != QLatin1String("-c")) return false;
  const QString& script = command[2];
  // Elsewhen's zone table: "LOCAL|<zone>", then "<zone>|<abbreviation>|<+hhmm>" for the
  // local zone and each one asked about, as timedatectl and date print them.
  if (script.startsWith(QLatin1String("tz=$(timedatectl show -p Timezone --value)"))) {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    auto line = [&](const QByteArray& id) {
      const QTimeZone zone(id);
      if (!zone.isValid()) return QByteArray();
      const int offset = zone.offsetFromUtc(now);
      const QString z = QStringLiteral("%1%2%3").arg(offset < 0 ? QLatin1Char('-') : QLatin1Char('+'))
                            .arg(qAbs(offset) / 3600, 2, 10, QLatin1Char('0')).arg(qAbs(offset) % 3600 / 60, 2, 10, QLatin1Char('0'));
      QString abbreviation = zone.abbreviation(now);
      if (abbreviation.isEmpty() || abbreviation.contains(QLatin1Char(' '))) abbreviation = z; // as date does without a name
      return id + '|' + abbreviation.toUtf8() + '|' + z.toUtf8() + '\n';
    };
    const QByteArray local = QTimeZone::systemTimeZoneId();
    result.out = "LOCAL|" + local + '\n' + line(local);
    for (int i = 4; i < command.size(); i++) result.out += line(command[i].toUtf8());
    return true;
  }
  if (script.startsWith(QLatin1String("path=$(readlink -f -- \"$1\") && printf")) && command.size() == 5) {
    const QString path = resolvedPath(command[4]);
    if (path.isEmpty()) {
      result.exitCode = 1;
      return true;
    }
    result.out = posixPath(path).toUtf8() + '\n' + fileSignature(path) + '\n';
    return true;
  }
  if (script.startsWith(QLatin1String("dims=$(magick identify -ping")) && command.size() == 5) {
    const QString native = nativePath(command[4]);
    const QSize size = QImageReader(native).size();
    if (size.isValid()) result.out = QByteArray::number(size.width()) + ' ' + QByteArray::number(size.height());
    result.out += '\n' + fileSignature(native) + '\n';
    return true;
  }
  if (script.startsWith(QLatin1String("target=$(readlink -f \"$1\"); if [[ -e $target ]]")) && command.size() == 6) {
    // The link's target, or else the first still in the theme's backgrounds.
    QString path = resolvedPath(command[4]);
    if (path.isEmpty()) {
      const QDir dir(nativePath(command[5]));
      const QStringList images = dir.entryList({QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.png"), QStringLiteral("*.webp")},
                                               QDir::Files, QDir::Name);
      if (!images.isEmpty()) path = dir.filePath(images.first());
    }
    if (!path.isEmpty()) result.out = posixPath(path).toUtf8() + '\n';
    return true;
  }
  return false;
}

bool runBuiltin(const QStringList& wrapped, BuiltinResult& result) {
  const QStringList command = unwrapCommand(wrapped);
  const QString name = programName(command);
  if (name == QLatin1String("hyprctl")) return hyprctl(command.mid(1), result);
  if (name == QLatin1String("winakase-audio")) return audioDevices(command.mid(1), result);
  if (name == QLatin1String("winakase-plugin-allow")) { // <id> [--revoke]
    const bool may = command.value(2) != QLatin1String("--revoke");
    if (!plugins::allow(command.value(1), may)) {
      result.err = "winakase-plugin-allow: not a plugin's id\n";
      result.exitCode = 1;
    } else if (gIpcCall && !command.contains(QLatin1String("--quiet"))) {
      gIpcCall(QStringLiteral("shell"), QStringLiteral("reloadPlugins"), {}, nullptr); // it starts over, with what it was refused
    }
    return true;
  }
  // The night light's own line of bash (Service.qml): what it does, without the bash.
  static const QRegularExpression night(QStringLiteral(R"(^omarchy-runs-hyprsunset \|\| .*hyprctl hyprsunset temperature (\d+))"));
  if (name == QLatin1String("bash"))
    if (const auto m = night.match(command.value(2)); m.hasMatch())
      return hyprctl({QStringLiteral("hyprsunset"), QStringLiteral("temperature"), m.captured(1)}, result);
  if (name == QLatin1String("omarchy-runs-hyprsunset")) return true; // it is the shell's own
  if (name == QLatin1String("omarchy-toggle-nightlight")) return toggleNightlight(command.value(1) == QLatin1String("--status"), result);
  if (name == QLatin1String("omarchy-bluetooth") || name == QLatin1String("omarchy-bluetooth-device") || name == QLatin1String("omarchy-bluetooth-power"))
    return bluetooth(name, command.mid(1), result);
  if (name == QLatin1String("omarchy-brightness-display")) return screenBrightness(command.mid(1), result);
  if (name == QLatin1String("omarchy-monitor-state")) {
    result.out = display::state();
    return true;
  }
  if (arrange::run(name, command.mid(1), result.exitCode, result.out, result.err)) return true;
  if (menuGuards(command, result)) return true;
  if (name == QLatin1String("omarchy-capture-qr") && command.size() == 2) { // a picture's file: only says what is in it
    const QString said = qr::read(QImage(nativePath(command[1])));
    result.out = said.toUtf8() + (said.isEmpty() ? "" : "\n");
    result.exitCode = said.isEmpty() ? 1 : 0;
    return true;
  }
  if (name == QLatin1String("omarchy-hw-webcam")) {
    result.exitCode = hasWebcam() ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("omarchy-capture-webcam-list")) {
    int n = 0;
    for (const std::wstring& camera : webcams()) result.out += "video" + QByteArray::number(n++) + "  " + QString::fromStdWString(camera).toUtf8() + '\n';
    return true;
  }
  if (name.startsWith(QLatin1String("omarchy-capture-"))) {
    QString error;
    if (capture::run(QStringList{name} + command.mid(1), result.exitCode, error)) {
      if (!error.isEmpty()) {
        qWarning("capture: %s", qPrintable(error));
        result.err = "winakase: " + error.toUtf8() + '\n';
        result.exitCode = 1;
      }
      return true;
    }
  }
  if (name == QLatin1String("winakase-paste") || name == QLatin1String("winakase-type")) {
    auto* keys = wm::Hotkeys::instance();
    result.exitCode = keys ? 0 : 1;
    if (keys && name == QLatin1String("winakase-paste")) keys->paste();
    else if (keys) keys->type(command.value(1));
    return true;
  }
  if (name == QLatin1String("winakase-timer")) {
    result.exitCode = timers::run(command.mid(1), result.out) ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("winakase-notify")) {
    QString error;
    const int id = NotificationServer::notify(command.mid(1), error);
    if (id) result.out = "u " + QByteArray::number(id) + '\n';
    else result.err = "winakase: " + error.toUtf8() + '\n';
    result.exitCode = id ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("scan-plugins")) return scanPlugins(command.mid(1), result);
  // Quit Winakase (System menu): the normal way out, which puts the windows, the
  // taskbar and the notification banners back. After the command has answered.
  if (name == QLatin1String("winakase-quit")) {
    qInfo("quit requested");
    QTimer::singleShot(200, QCoreApplication::instance(), [] { QCoreApplication::quit(); });
    return true;
  }
  if (name == QLatin1String("xkbcli") && command.value(1) == QLatin1String("list")) {
    result.out = keyboard::xkbList();
    return true;
  }
  // Super + I: Windows' input languages are its layouts.
  if (name == QLatin1String("omarchy-input-method") && command.value(1) == QLatin1String("cycle")) {
    result.exitCode = keyboard::switchTo(command.value(2) == QLatin1String("back") ? QStringLiteral("prev") : QStringLiteral("next")) ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("omarchy-shell")) {
    // Git's bash turns /c/Users into C:/Users on the way to a Windows program; the shell's
    // own files are /C:/Users.
    QStringList words = command.mid(1);
    static const QRegularExpression drive(QStringLiteral("^[A-Za-z]:[/\\\\]"));
    for (QString& word : words)
      if (drive.match(word).hasMatch()) word = posixPath(QDir::fromNativeSeparators(word));
    return omarchyShell(words, result);
  }
  if (name == QLatin1String("omarchy-launch-browser")) return launchBrowser(command.mid(1), result);
  // A web app: a window of a Chromium browser without its bars. Every Windows has Edge.
  if (name == QLatin1String("omarchy-launch-webapp")) return launchBrowser(command.mid(1), result, true);
  if (name == QLatin1String("winakase-app-id") && command.size() == 3) {
    auto* hypr = Hyprland::instance();
    if (hypr) hypr->expectTerminal(command[1], command[2]);
    result.exitCode = hypr ? 0 : 1;
    return true;
  }
  // System > Screensaver. When nobody is there Windows starts it (screensaver.cpp).
  if (name == QLatin1String("omarchy-launch-screensaver")) {
    if (command.contains(QLatin1String("force")) || screensaver::on()) screensaver::start();
    return true;
  }
  if (name == QLatin1String("omarchy-toggle-screensaver")) {
    if (screensaver::toggle())
      launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("-u"), QStringLiteral("low"), QStringLiteral("-g"), QStringLiteral("\U000f1104"),
                      screensaver::on() ? QStringLiteral("Screensaver enabled") : QStringLiteral("Screensaver disabled")});
    return true;
  }
  if (name == QLatin1String("winakase-screensaver")) {
    if (command.value(1) == QLatin1String("on")) result.exitCode = screensaver::on() ? 0 : 1;
    else if (command.value(1) == QLatin1String("settings")) screensaver::settings();
    else {
      result.exitCode = 2;
      result.err = "Usage: winakase-screensaver on|settings\n";
    }
    return true;
  }
  if (name == QLatin1String("winakase-icon-sheet")) {
    result.exitCode = command.size() == 4 && drawIconSheet(nativePath(command[1]), nativePath(command[2]), QColor(command[3])) ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("omarchy-media-ascii") || name == QLatin1String("omarchy-transcode-ascii")) {
    QString out, error;
    result.exitCode = screensaver::transcode(command.mid(1), out, error) ? 0 : 1;
    if (!out.isEmpty()) result.out = (out + QLatin1Char('\n')).toUtf8();
    if (!error.isEmpty()) result.err = (error + QLatin1Char('\n')).toUtf8();
    return true;
  }
  if (name == QLatin1String("omarchy-audio-output-volume")) return outputVolume(command.value(1), result);
  if (name == QLatin1String("omarchy-audio-output-switch") && command.size() == 1) return switchOutput(result);
  if (name == QLatin1String("omarchy-battery-status")) {
    const QString status = batteryStatus(command.value(1) == QLatin1String("--shell"));
    if (!status.isEmpty()) result.out = (status + QLatin1Char('\n')).toUtf8();
    return true;
  }
  if (name == QLatin1String("omarchy-battery-present") || name == QLatin1String("omarchy-hw-laptop")) {
    result.exitCode = readBattery().present ? 0 : 1;
    return true;
  }
  if (name.startsWith(QLatin1String("omarchy-powerprofiles-")) || name == QLatin1String("busctl")) return powerProfiles(name, command.mid(1), result);
  if (name == QLatin1String("omarchy-hyprland-window-transparency-toggle")) {
    auto* wm = wm::WindowManager::instance();
    if (!wm) return false;
    wm->toggleTransparency();
    return true;
  }
  // omarchy-theme-set calls one command for each app a theme reaches.
  static const QHash<QString, QString> themed{{QStringLiteral("omarchy-theme-set-gnome"), QStringLiteral("windows")},
                                              {QStringLiteral("omarchy-restart-terminal"), QStringLiteral("terminal")},
                                              {QStringLiteral("omarchy-theme-set-vscode"), QStringLiteral("vscode")},
                                              {QStringLiteral("omarchy-theme-set-obsidian"), QStringLiteral("obsidian")},
                                              {QStringLiteral("omarchy-theme-set-browser"), QStringLiteral("chrome")}};
  if (themed.contains(name) || name == QLatin1String("winakase-theme-app")) {
    const QString app = themed.value(name, command.value(1)), how = themed.contains(name) ? QString() : command.value(2);
    QString error;
    bool ok = themeapps::names().contains(app) && (how.isEmpty() || how == QLatin1String("on") || how == QLatin1String("off") || how == QLatin1String("toggle"));
    if (!ok) error = QStringLiteral("Usage: winakase-theme-app <%1> [on|off|toggle]").arg(themeapps::names().join(QLatin1Char('|')));
    else if (how.isEmpty()) {
      ok = themeapps::apply(app, error);
      // Omarchy has no command for Zed: it goes with the other editors.
      if (QString other; name == QLatin1String("omarchy-theme-set-vscode") && !themeapps::apply(QStringLiteral("zed"), other)) {
        ok = false;
        error += (error.isEmpty() ? QString() : QStringLiteral("; ")) + other;
      }
    } else ok = themeapps::include(app, how == QLatin1String("toggle") ? !themeapps::included(app) : how == QLatin1String("on"), error);
    if (!error.isEmpty()) result.err = (error + QLatin1Char('\n')).toUtf8();
    result.exitCode = ok ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("winakase-console-agent")) {
    auto* wm = wm::WindowManager::instance();
    result.exitCode = wm && wm->seedConsole() ? 0 : 1;
    return true;
  }
  if (dictation::run(name, command.mid(1), result.exitCode, result.out, result.err)) return true;
  if (name == QLatin1String("winakase-audio")) return audioLevel(command.mid(1), result);
  if (name == QLatin1String("omarchy-default-dictation") && command.size() == 1) {
    result.out = (dictation::current() + QLatin1Char('\n')).toUtf8();
    return true;
  }
  if (name == QLatin1String("omarchy-default-browser") && command.size() == 1) {
    result.out = (currentDefault(QStringLiteral("browser")) + QLatin1Char('\n')).toUtf8();
    return true;
  }
  // The keybindings list (Learn > Keybindings): what our hotkeys really bind.
  if (name == QLatin1String("omarchy-menu-keybindings")) {
    auto* hotkeys = wm::Hotkeys::instance();
    if (!hotkeys) return false;
    if (command.value(1) == QLatin1String("--dispatch") && command.value(2) == QLatin1String("winakase")) {
      result.exitCode = hotkeys->run(command.value(3)) ? 0 : 1;
      return true;
    }
    result.out = (hotkeys->records().join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    return true;
  }
  // omarchy-launch-app -- gtk-launch [--] <id>.desktop: a Start menu app.
  {
    QStringList launch = command;
    if (programName(launch) == QLatin1String("omarchy-launch-app")) {
      launch = launch.mid(1);
      if (launch.value(0) == QLatin1String("--")) launch = launch.mid(1);
    }
    if (programName(launch) == QLatin1String("gtk-launch")) {
      launch = launch.mid(1);
      if (launch.value(0) == QLatin1String("--")) launch = launch.mid(1);
      auto* apps = DesktopEntries::instance();
      if (!apps || launch.isEmpty()) return false;
      result.exitCode = apps->launch(launch.first()) ? 0 : 1;
      return true;
    }
  }
  // The workspace layout lives in winakase-wm, not in Hyprland's config files.
  if (name == QLatin1String("omarchy-hyprland-workspace-layout-current")) {
    auto* wm = wm::WindowManager::instance();
    if (!wm) return false;
    const int ws = command.size() > 1 && command[1].toInt() > 0 ? command[1].toInt() : wm->activeWorkspace();
    result.out = wm->layoutOf(ws).toUtf8() + '\n';
    return true;
  }
  if (name == QLatin1String("omarchy-hyprland-workspace-layout-default")) {
    auto* wm = wm::WindowManager::instance();
    if (!wm) return false;
    const QString mode = command.value(1);
    if (mode.isEmpty()) result.out = wm->defaultLayout().toUtf8() + '\n';
    else if (mode == QLatin1String("dwindle") || mode == QLatin1String("floating") || mode == QLatin1String("scrolling")) wm->setDefaultLayout(mode);
    else {
      result.err = "Usage: omarchy-hyprland-workspace-layout-default [dwindle|floating|scrolling]\n";
      result.exitCode = 1;
    }
    return true;
  }
  if (name == QLatin1String("omarchy-hyprland-workspace-layout-toggle")) {
    auto* wm = wm::WindowManager::instance();
    if (!wm) return false;
    const QString target = command.value(1, QStringLiteral("next"));
    if (target == QLatin1String("dwindle") || target == QLatin1String("floating") || target == QLatin1String("scrolling"))
      wm->setLayout(wm->activeWorkspace(), target);
    else if (target == QLatin1String("next") || target == QLatin1String("back")) wm->cycleLayout(target == QLatin1String("back"));
    else {
      result.exitCode = 1;
      result.err = "Usage: omarchy-hyprland-workspace-layout-toggle [back|dwindle|floating]\n";
    }
    return true;
  }
  // The idle service's helper watches D-Bus for apps that inhibit the screensaver. There
  // is no D-Bus here: 78 (EX_CONFIG) is the exit it takes as "unavailable, don't restart".
  if (name.startsWith(QLatin1String("python")) && command.size() >= 2 &&
      command[1].endsWith(QLatin1String("/services/idle/screensaver.py"))) {
    result.exitCode = 78;
    return true;
  }
  // The wallpaper the shell has changed to, for the scripts and the next start.
  if (name == QLatin1String("ln") && command.size() == 5 && command[1] == QLatin1String("-nsf") && command[2] == QLatin1String("--")) {
    const QString target = nativePath(command[3]), link = nativePath(command[4]);
    if (!link.endsWith(QLatin1String("/.local/state/omarchy/current/background"))) return false;
    if (!QFileInfo(target).isFile() || !linkWallpaper(link, target)) result.exitCode = 1;
    return true;
  }
  if (name == QLatin1String("find")) return find(command.mid(1), result);
  // What "monospace" stands for (see main): fc-match's answer on Linux.
  if (name == QLatin1String("fc-match") && command.contains(QLatin1String("monospace"))) {
    if (fonts::monospace().isEmpty()) return false;
    result.out = fonts::monospace().toUtf8();
    return true;
  }
  if (name == QLatin1String("omarchy-font-current") || name == QLatin1String("omarchy-font-list")) {
    const QStringList names = name.endsWith(QLatin1String("list")) ? fonts::list() : QStringList{fonts::monospace()};
    result.out = (names.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    return true;
  }
  if (name == QLatin1String("omarchy-font-set")) {
    QString error;
    if (command.size() != 2 || command[1].startsWith(QLatin1Char('-'))) error = QStringLiteral("Usage: omarchy-font-set <font-name>");
    else fonts::set(command[1], error);
    if (!error.isEmpty()) result.err = (error + QLatin1Char('\n')).toUtf8();
    else launchDetached({QStringLiteral("omarchy-hook"), QStringLiteral("font-set"), command[1]});
    result.exitCode = error.isEmpty() ? 0 : 1;
    return true;
  }
  if (name == QLatin1String("readlink") && command.size() == 3 && command[1] == QLatin1String("-f")) {
    const QString path = resolvedPath(command[2]);
    if (path.isEmpty()) {
      result.exitCode = 1;
      return true;
    }
    result.out = posixPath(path).toUtf8() + '\n';
    return true;
  }
  // bash -c '[[ -f $HOME/... ]] && echo yes || echo no': the shell's flags, such as the
  // hidden bar's.
  if (name == QLatin1String("bash") && command.size() == 3 && command[1] == QLatin1String("-c")) {
    static const QRegularExpression flag(QStringLiteral(R"re(^\[\[ -f "?\$HOME/([\w./-]+)"? \]\] && echo yes \|\| echo no$)re"));
    if (const auto m = flag.match(command[2].trimmed()); m.hasMatch()) {
      const QFileInfo file(nativePath(qEnvironmentVariable("HOME")) + QLatin1Char('/') + m.captured(1));
      result.out = file.isFile() ? "yes\n" : "no\n";
      return true;
    }
  }
  return backgroundScript(command, result);
}

// The shell's names for files, /C:/Users/me, as Git's bash has them: /c/Users/me.
static QString bashPaths(QString text) {
  static const QRegularExpression drive(QStringLiteral(R"re((?<![\w/])/([A-Za-z]):(?=/))re"));
  for (qsizetype at = 0;;) {
    const auto m = drive.match(text, at);
    if (!m.hasMatch()) return text;
    text.replace(m.capturedStart(1), 2, m.captured(1).toLower());
    at = m.capturedEnd(1);
  }
}

bool resolveScript(const QStringList& wrapped, QString& program, QStringList& args) {
  const QStringList command = unwrapCommand(wrapped);
  const QString name = programName(command);
  if (name.isEmpty() || gBinDir.isEmpty()) return false;
  if ((name == QLatin1String("bash") || name == QLatin1String("sh")) && command.size() >= 3 &&
      (command[1] == QLatin1String("-c") || command[1] == QLatin1String("-lc"))) {
    program = QCoreApplication::applicationDirPath() + QStringLiteral("/winakase.exe");
    args = QStringList{QStringLiteral("--bash"), bashPaths(command[2])};
    for (const QString& arg : command.mid(3)) args << bashPaths(arg);
    return true;
  }
  for (const char* own : kOwnCommands) {
    if (name != QLatin1String(own) || !name.startsWith(QLatin1String("omarchy-"))) continue;
    program = QCoreApplication::applicationDirPath() + QStringLiteral("/winakase.exe");
    args = QStringList{QStringLiteral("--own")} + QStringList{name} + command.mid(1);
    return true;
  }
  const QString script = gBinDir + QLatin1Char('/') + name + QStringLiteral(".ps1");
  // omarchy-launch-terminal opens a plain terminal without bash, a command's with it.
  if (!QFileInfo::exists(script) || (command.size() > 1 && gRuns.contains(name))) {
    if (!gRuns.contains(name)) return false;
    program = QCoreApplication::applicationDirPath() + QStringLiteral("/winakase.exe");
    args = QStringList{QStringLiteral("--run"), name};
    for (const QString& arg : command.mid(1)) args << bashPaths(arg);
    return true;
  }
  static const QString shell = [] {
    const QString pwsh = QStandardPaths::findExecutable(QStringLiteral("pwsh"));
    return pwsh.isEmpty() ? QStringLiteral("powershell.exe") : pwsh;
  }();
  program = shell;
  args = QStringList{QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"),
                     QStringLiteral("Bypass"), QStringLiteral("-File"), script}
         + command.mid(1);
  return true;
}

bool canRun(const QStringList& command) {
  static const QSet<QString> inProcess{QStringLiteral("omarchy-launch-screensaver"), QStringLiteral("omarchy-toggle-screensaver"), QStringLiteral("winakase-screensaver"), QStringLiteral("omarchy-transcode-ascii"), QStringLiteral("omarchy-media-ascii"), QStringLiteral("hyprctl"), QStringLiteral("omarchy-shell"), QStringLiteral("omarchy-launch-browser"),
                                       QStringLiteral("omarchy-launch-webapp"), QStringLiteral("omarchy-audio-output-volume"), QStringLiteral("omarchy-input-method"),
                                       QStringLiteral("omarchy-menu-keybindings"), QStringLiteral("omarchy-hyprland-workspace-layout-toggle"),
                                       QStringLiteral("omarchy-capture-screenshot"), QStringLiteral("omarchy-capture-text"),
                                       QStringLiteral("omarchy-capture-color"), QStringLiteral("omarchy-capture-screenrecording"), QStringLiteral("omarchy-capture-webcam-resize"),
                                       QStringLiteral("omarchy-audio-output-switch"), QStringLiteral("omarchy-battery-status"), QStringLiteral("omarchy-dictation"), QStringLiteral("omarchy-voice"),
                                       QStringLiteral("omarchy-bluetooth"), QStringLiteral("omarchy-bluetooth-device"), QStringLiteral("omarchy-bluetooth-power"),
                                       QStringLiteral("omarchy-battery-present"), QStringLiteral("omarchy-brightness-display"), QStringLiteral("omarchy-monitor-state"),
                                       QStringLiteral("omarchy-toggle-nightlight"), QStringLiteral("omarchy-runs-hyprsunset"), QStringLiteral("omarchy-powerprofiles-list"), QStringLiteral("omarchy-powerprofiles-set"),
                                       QStringLiteral("omarchy-hyprland-window-transparency-toggle"), QStringLiteral("omarchy-font-current"),
                                       QStringLiteral("omarchy-font-list"), QStringLiteral("omarchy-font-set"), QStringLiteral("winakase-theme-app"),
                                       QStringLiteral("omarchy-theme-set-gnome"), QStringLiteral("omarchy-theme-set-vscode"), QStringLiteral("omarchy-restart-terminal"),
                                       QStringLiteral("omarchy-theme-set-obsidian"), QStringLiteral("omarchy-theme-set-browser"),
                                       QStringLiteral("omarchy-hyprland-monitor-scaling"), QStringLiteral("omarchy-hyprland-monitor-internal"),
                                       QStringLiteral("omarchy-hyprland-monitor-internal-mirror")};
  QString program;
  QStringList args;
  return !command.isEmpty() && (inProcess.contains(command.first()) || resolveScript(command, program, args));
}

void followAccountPath(QObject* parent) {
  const auto update = [] {
    const QString now = qEnvironmentVariable("PATH");
    const QString all = QString::fromStdWString(withAccountPath(now.toStdWString()));
    if (all == now) return;
    _wputenv_s(L"PATH", reinterpret_cast<const wchar_t*>(all.utf16()));
    qInfo("commands: PATH has new folders: %s", qPrintable(all.mid(now.size() + 1)));
  };
  update();
  for (const auto& [root, name] : kAccountPaths) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, name, 0, KEY_NOTIFY, &key) != ERROR_SUCCESS) continue;
    const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const auto arm = [key, event] {
      RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC, event, TRUE);
    };
    auto* notifier = new QWinEventNotifier(event, parent);
    QObject::connect(notifier, &QWinEventNotifier::activated, notifier, [arm, update] {
      arm(); // before reading: a change in between is told of again
      update();
    });
    QObject::connect(notifier, &QObject::destroyed, [key, event] {
      RegCloseKey(key);
      CloseHandle(event);
    });
    arm();
  }
}

namespace {

// The programs Omarchy's keys start that Windows doesn't come with. Omarchy has them
// installed from the beginning, so their keys offer to install them here.
struct Offer {
  const char* word; // in the key's command
  const char* program; // none: an app of the Start menu, by its package's name
  const char* package;
  const char* label;
};
constexpr Offer kOffers[] = {
    {"btop", "btop", "btop", "btop"},
    {"cliamp", "cliamp", "cliamp", "cliamp"},
    {"omarchy-launch-docker-tui", "lazydocker", "lazydocker", "lazydocker"},
    {"omarchy-launch-terminal-herdr", "herdr", "herdr", "Herdr"},
    {"omarchy-menu-herdr-keybindings", "herdr", "herdr", "Herdr"},
    {"obsidian", nullptr, "obsidian", "Obsidian"},
    {"1password", nullptr, "1password", "1Password"},
};

} // namespace

QStringList launchLine(const QString& app, const QString& focus) {
  const QStringList launch{QStringLiteral("omarchy-launch-app"), QStringLiteral("--"), app};
  if (focus.isEmpty()) return launch;
  // A window's class is its program's file name here.
  QString pattern = focus;
  if (pattern.endsWith(QLatin1Char('$'))) pattern = pattern.chopped(1) + QStringLiteral("(\\.exe)?$");
  return QStringList{QStringLiteral("omarchy-launch-or-focus"), pattern, QStringLiteral("--")} + launch;
}

bool knownOffer(const QString& word) {
  return std::any_of(std::begin(kOffers), std::end(kOffers), [&](const Offer& o) { return word == QLatin1String(o.word); });
}

QStringList orOffer(const QStringList& command) {
  for (const Offer& o : kOffers) {
    if (!command.contains(QLatin1String(o.word))) continue;
    const QString package = QString::fromLatin1(o.package), label = QString::fromLatin1(o.label);
    const bool here = o.program ? hasProgram(QString::fromLatin1(o.program))
                                : DesktopEntries::instance() && DesktopEntries::instance()->byId(package);
    qInfo("commands: a key for %s, which is %s", o.label, here ? "here" : "not installed: offered");
    if (here) break;
    return QStringList{QStringLiteral("omarchy-launch-tui"), QStringLiteral("--app-id=org.omarchy.terminal"), QStringLiteral("--title=") + label,
                       QStringLiteral("winakase-offer"), label, package}
           + command;
  }
  return command;
}

} // namespace winakase::qs

namespace winakase::qs {

bool resolveAny(const QStringList& command, QString& program, QStringList& args) {
  if (resolveScript(command, program, args)) return true;
  if (command.isEmpty() || command.first().isEmpty()) return false;
  // A script that names Linux's own Python runs with the one that is here.
  program = QCoreApplication::applicationDirPath() + QStringLiteral("/winakase.exe");
  args = QStringList{QStringLiteral("--bash"),
                     QStringLiteral("[[ -f $1 ]] && IFS= read -r first <\"$1\" && [[ $first == '#!/usr/bin/python'* ]] && set -- python3 \"$@\"; exec \"$@\""), QStringLiteral("bash")};
  for (const QString& arg : command) args << bashPaths(arg);
  return true;
}

void launchDetached(const QStringList& command, bool any) {
  BuiltinResult builtin;
  if (runBuiltin(command, builtin)) {
    recordCommand(QStringLiteral("builtin"), unwrapCommand(command));
    return;
  }
  QString program;
  QStringList args;
  if (!(any ? resolveAny(command, program, args) : resolveScript(command, program, args))) {
    recordCommand(QStringLiteral("dry-run"), unwrapCommand(command));
    return;
  }
  recordCommand(QStringLiteral("detached"), unwrapCommand(command));
  // Scripts run without a console window of their own; what they open (a terminal,
  // a browser) brings its own window.
  QProcess process;
  process.setProgram(program);
  process.setArguments(args);
  process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
  if (!process.startDetached()) qWarning("launchDetached: cannot start %s", qPrintable(program));
}

} // namespace winakase::qs
