#include "own_commands.h"

#include "clicommands.h"

#include "parallel.h"
#include "paths.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace winakase {
namespace {

struct Rule {
  QRegularExpression pattern;
  QString status;
  QString note;
};

// LF only: bash takes a CR for a part of the word before it, and a checkout on Windows
// has them.
QByteArray readText(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return {};
  return f.readAll().replace("\r\n", "\n");
}

bool writeText(const QString& path, const QByteArray& text) {
  QFile f(path);
  return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(text) == text.size();
}

QList<Rule> readRules(const QString& path) {
  QList<Rule> rules;
  for (const QString& raw : QString::fromUtf8(readText(path)).split(QLatin1Char('\n'))) {
    const QString line = raw.trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
    static const QRegularExpression fields(QStringLiteral(R"(^(\S+)\s+(\S+)(?:\s+(.*))?$)"));
    const auto m = fields.match(line);
    if (!m.hasMatch()) continue;
    rules << Rule{QRegularExpression(QRegularExpression::wildcardToRegularExpression(m.captured(1))), m.captured(2), m.captured(3)};
  }
  return rules;
}

// The "# omarchy:key=value" lines the router builds its help from. Routes in them are
// written "omarchy theme set"; here the program is winakase.
QByteArray header(const QByteArray& script, bool hidden) {
  QByteArray out;
  for (const QByteArray& line : script.split('\n')) {
    if (!line.startsWith('#') && !line.trimmed().isEmpty()) break;
    if (!line.startsWith("# omarchy:")) continue;
    // Of a command that only says why it doesn't run, its place and summary: with its
    // arguments the router would ask for the missing ones instead of running it.
    if (hidden && !line.startsWith("# omarchy:group=") && !line.startsWith("# omarchy:name=") && !line.startsWith("# omarchy:summary=")) continue;
    out += line + '\n';
  }
  if (hidden) out += "# omarchy:hidden=true\n";
  return out.replace("omarchy ", "winakase ");
}

// In single quotes for bash.
QByteArray quoted(const QString& text) {
  QByteArray t = text.toUtf8();
  return '\'' + t.replace("'", "'\\''") + '\'';
}

QByteArray stampOf(const QStringList& sources) {
  QCryptographicHash hash(QCryptographicHash::Sha1);
  hash.addData(QByteArray("11 ") + paths().version.toUtf8()); // the format of what is written below
  for (const QString& source : sources) {
    const QFileInfo info(source);
    const QFileInfoList files = info.isDir() ? QDir(source).entryInfoList(QDir::Files, QDir::Name) : QFileInfoList{info};
    for (const QFileInfo& f : files)
      hash.addData((f.fileName() + QLatin1Char(' ') + QString::number(f.size()) + QLatin1Char(' ') + QString::number(f.lastModified().toMSecsSinceEpoch())).toUtf8());
  }
  return hash.result().toHex();
}

// jq and gum, copied out: Windows runs a program in an installed package's folder only for
// the package itself, and "Permission denied" is what the scripts got.
bool prepareTools(const QString& target) {
#if defined(_M_ARM64)
  const QString arch = QStringLiteral("arm64");
#else
  const QString arch = QStringLiteral("x64");
#endif
  const QString from = paths().installed ? QCoreApplication::applicationDirPath() + QStringLiteral("/tools")
                                         : paths().resources + QStringLiteral("/build-tools/") + arch;
  if (!QDir().mkpath(target)) return false;
  bool ok = true;
  for (const QString& name : {QStringLiteral("jq.exe"), QStringLiteral("gum.exe")}) {
    const QFileInfo source(from + QLatin1Char('/') + name), copy(target + QLatin1Char('/') + name);
    if (!source.exists() || (copy.exists() && copy.size() == source.size() && copy.lastModified() == source.lastModified())) continue;
    QFile::remove(copy.filePath());
    if (QFile::copy(source.filePath(), copy.filePath())) continue;
    qWarning("commands: cannot copy %s", qPrintable(name)); // in use: the old one stays
    ok = ok && copy.exists();
  }
  return ok;
}

} // namespace

bool prepareCommands(const QString& omarchySource, const QString& target) {
  const QString bin = omarchySource + QStringLiteral("/bin");
  const QString scripts = paths().resources + QStringLiteral("/windows/bin");
  const QString table = paths().resources + QStringLiteral("/windows/commands.txt");
  const QString stampFile = target + QStringLiteral("/.stamp");
  const QString tools = paths().resources + QStringLiteral("/windows/tools-bin");
  if (!prepareTools(QFileInfo(target).path() + QStringLiteral("/tools"))) return false;
  const QByteArray stamp = stampOf({bin, scripts, table, tools, QCoreApplication::applicationFilePath()});
  if (readText(stampFile) == stamp) return true;

  QDir(target).removeRecursively();
  if (!QDir().mkpath(target)) return false;
  const QList<Rule> rules = readRules(table);
  if (rules.isEmpty()) {
    qWarning("commands: cannot read %s", qPrintable(table));
    return false;
  }

  // The router: its routes start with the program's name, which is winakase here.
  QByteArray router = readText(bin + QStringLiteral("/omarchy"));
  if (router.isEmpty()) return false;
  router.replace("omarchy ", "winakase ");

  QStringList names = QDir(bin).entryList({QStringLiteral("omarchy-*")}, QDir::Files);
  names << QStringLiteral("hyprctl");
  QHash<QString, int> counts;
  QList<std::pair<QString, QByteArray>> files;
  // jq ends its lines with CR LF on Windows unless asked not to, and the CR ends up in the
  // scripts' variables.
  if (!writeText(target + QStringLiteral("/jq"), "#!/bin/bash\nexec \"$WINAKASE_TOOLS/jq.exe\" --binary \"$@\"\n")) return false;
  // Linux tools the scripts call, as far as Windows has something for them.
  for (const QString& tool : QDir(tools).entryList(QDir::Files))
    if (!writeText(target + QLatin1Char('/') + tool, readText(tools + QLatin1Char('/') + tool))) return false;
  // What the shell may run: these of the tools, and the scripts of Omarchy's below.
  QByteArray runs = "wl-copy\nwl-paste\nxdg-open\ntimedatectl\n";
  QSet<QByteArray> groups; // with something to show in the help
  for (const QString& tool : QDir(tools).entryList({QStringLiteral("omarchy-*"), QStringLiteral("winakase-*")}, QDir::Files))
    if (!names.contains(tool)) runs += tool.toUtf8() + '\n'; // Winakase's own additions
  for (const QString& name : names) {
    const QByteArray original = readText(bin + QLatin1Char('/') + name);
    const QString script = scripts + QLatin1Char('/') + name + QStringLiteral(".ps1");
    QString status = QStringLiteral("planned"), note;
    const QString ownBash = tools + QLatin1Char('/') + name;
    const bool own = std::any_of(std::begin(kOwnCommands), std::end(kOwnCommands), [&](const char* c) { return name == QLatin1String(c); });
    if (own || QFileInfo::exists(ownBash) || QFileInfo::exists(script)) status = QStringLiteral("windows");
    else {
      for (const Rule& rule : rules) {
        if (!rule.pattern.match(name).hasMatch()) continue;
        status = rule.status;
        note = rule.note;
        break;
      }
    }
    counts[status]++;

    QByteArray text = "#!/bin/bash\n";
    if (status == QLatin1String("as-is")) {
      text = original;
      const auto prelude = [&text](const QByteArray& lines) { text.insert(text.indexOf('\n') + 1, lines); };
      // Git's own ln copies instead of linking. A symbolic link of Windows' own takes an
      // account that may make them (developer mode); a hard link names the same file, too.
      if (text.contains(" ln -s") || text.contains(" ln -nsf"))
        prelude("ln() { MSYS=winsymlinks:nativestrict command ln \"$@\" 2>/dev/null || command ln -f \"${@: -2}\" 2>/dev/null || command ln \"$@\"; }\n");
      // An app the user has left out of the theme, as Omarchy's own editors have it.
      static const QRegularExpression themed(QStringLiteral("^omarchy-theme-set-(claude|pi|t3code|herdr-app)$"));
      if (const auto m = themed.match(name); m.hasMatch())
        prelude("[[ $# == 0 && -f $HOME/.local/state/omarchy/toggles/skip-" + m.captured(1).toUtf8() + "-theme-changes ]] && exit 0\n");
      // These compare a wallpaper's path with what realpath makes of it: the folders' own
      // names, not those of Omarchy's that lead to them.
      if (name == QLatin1String("omarchy-theme-set") || name == QLatin1String("omarchy-theme-bg-next") || name == QLatin1String("omarchy-theme-bg-switcher"))
        text.replace("/.local/state/omarchy/", "/.local/state/winakase/").replace("/.config/omarchy/", "/.config/winakase/");
      // Docker Desktop takes its orders from the user.
      if (name == QLatin1String("omarchy-install-docker-dbs")) text.replace("sudo docker ", "docker ");
      // Git's cp is older than --update=none, which is what -n means.
      text.replace("cp -r --update=none ", "cp -rn ");
      // The shell knows it as /C:/... or C:/...
      if (name == QLatin1String("omarchy-theme-bg-next"))
        text.replace("  INDEX=-1\n", "  [[ $CURRENT_BACKGROUND != /[A-Za-z]:* ]] || CURRENT_BACKGROUND=${CURRENT_BACKGROUND#/}\n"
                                     "  [[ -z $CURRENT_BACKGROUND ]] || CURRENT_BACKGROUND=$(cygpath -u \"$CURRENT_BACKGROUND\")\n  INDEX=-1\n");
      // Git for Windows ends the lines of what it fetches with CR LF, which bash takes for a
      // part of them. The clone keeps the setting.
      text.replace("git clone --", "git clone -c core.autocrlf=false --");
      // Git's /proc/meminfo has only this one, and means by it what is available.
      // It has every picture opened by ImageMagick or ffmpeg first, which Windows doesn't come with.
      if (name == QLatin1String("omarchy-theme-bg-set")) {
        const auto from = text.indexOf("BACKGROUND_VALID=false\n"), to = text.indexOf("if [[ $BACKGROUND_VALID == false ]]; then\n  echo");
        if (from > 0 && to > from) text.replace(from, to - from, "BACKGROUND_VALID=false\n[[ $MIME_TYPE != image/* && $MIME_TYPE != video/* ]] || BACKGROUND_VALID=true\n\n");
        else qWarning("commands: omarchy-theme-bg-set has changed, its check of the picture stays");
      }
      if (name == QLatin1String("omarchy-system-stats")) text.replace("MemAvailable:", "MemFree:");
      // The menu has no terminal to ask in, which a plugin that lacks something needs.
      if (name == QLatin1String("omarchy-menu-plugin"))
        text.replace("\"omarchy-plugin-$1\" \"$id\"", "[[ $1 != enable ]] || winakase-plugin-check \"$id\" >/dev/null 2>&1\n"
                                                     "  if (($? == 3)); then omarchy-launch-floating-terminal-with-presentation \"omarchy-plugin-enable $(printf '%q' \"$id\")\"\n"
                                                     "  else \"omarchy-plugin-$1\" \"$id\"; fi");
      // What the plugin needs, and whether it may run programs, before it runs.
      if (name == QLatin1String("omarchy-plugin-enable"))
        text.replace("result=$(omarchy-shell shell enablePlugin", "winakase-plugin-check --enable \"$id\" || exit 1\nresult=$(omarchy-shell shell enablePlugin");
      if (name == QLatin1String("omarchy-plugin-remove"))
        text.replace("omarchy-shell shell rescanPlugins", "\"$WINAKASE_CLI\" --in-shell winakase-plugin-allow \"$id\" --revoke --quiet >/dev/null || true\nomarchy-shell shell rescanPlugins");
      runs += name.toUtf8() + '\n';
    } else if (own) {
      text += header(original, false) + "exec \"$WINAKASE_CLI\" --own " + name.toUtf8() + " \"$@\"\n";
    } else if (QFileInfo::exists(ownBash)) {
      text += header(original, false) + readText(ownBash);
      runs += name.toUtf8() + '\n';
    } else if (status == QLatin1String("windows")) {
      const QByteArray own = header(readText(script), false);
      text += (own.isEmpty() ? header(original, false) : own) +
              "exec \"$WINAKASE_PWSH\" -NoLogo -NoProfile -ExecutionPolicy Bypass -File \"$WINAKASE_SCRIPTS/" + name.toUtf8() + ".ps1\" \"$@\"\n";
    } else if (status == QLatin1String("shell")) {
      text += header(original, false) + "exec \"$WINAKASE_CLI\" --in-shell " + name.toUtf8() + " \"$@\"\n";
    } else if (status == QLatin1String("no")) {
      text += header(original, true) + "exit 1\n";
    } else if (status == QLatin1String("nothing")) {
      text += header(original, true) + "exit 0\n";
      runs += name.toUtf8() + '\n';
    } else {
      const QString why = status == QLatin1String("linux") ? QStringLiteral("%1 is for Linux only. On Windows: %2.").arg(name, note)
                                                         : QStringLiteral("%1 doesn't work on Windows yet.").arg(name);
      text += header(original, true) + "echo " + quoted(why) + " >&2\nexit 127\n";
    }
    files.append({target + QLatin1Char('/') + name, text});
    if (name.startsWith(QLatin1String("omarchy-")) && !text.contains("\n# omarchy:hidden=true")) {
      static const QRegularExpression group(QStringLiteral("^# omarchy:group=(.+)$"), QRegularExpression::MultilineOption);
      const auto m = group.match(QString::fromUtf8(text));
      groups << (m.hasMatch() ? m.captured(1).trimmed() : name.section(QLatin1Char('-'), 1, 1)).toUtf8();
    }
  }
  if (!inParallel(files.size(), [&files = std::as_const(files)](qsizetype i) { return writeText(files[i].first, files[i].second); })) return false;
  QByteArray shown;
  for (const QByteArray& line : router.split('\n')) {
    if (line.startsWith("GROUP_DESCRIPTIONS[") && !groups.contains(line.mid(19, line.indexOf(']') - 19))) continue;
    shown += line + '\n';
  }
  shown.chop(1);
  if (!writeText(target + QStringLiteral("/omarchy"), shown)) return false;
  if (!writeText(target + QStringLiteral("/.runs"), runs)) return false;
  qInfo("commands: %d as they are, %d in Windows scripts, %d in the shell, %d always no, %d planned, %d Linux only", counts.value(QStringLiteral("as-is")),
        counts.value(QStringLiteral("windows")), counts.value(QStringLiteral("shell")), counts.value(QStringLiteral("no")), counts.value(QStringLiteral("planned")),
        counts.value(QStringLiteral("linux")));
  return writeText(stampFile, stamp);
}

} // namespace winakase
