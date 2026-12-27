#include "stage.h"

#include "clicommands.h"
#include "parallel.h"
#include "paths.h"
#include "unpacking.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QTextStream>

#include <windows.h>

#include <optional>
#include <thread>

namespace winakase {
namespace {

QString themeColor(const QString& colorsToml, const QString& key) {
  QFile f(colorsToml);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
  const QRegularExpression re(QStringLiteral(R"re(^\s*%1\s*=\s*"(#[0-9a-fA-F]{6})")re").arg(key), QRegularExpression::MultilineOption);
  return re.match(QString::fromUtf8(f.readAll())).captured(1);
}

// omarchy-theme-bg-generate's counterpart: a theme without backgrounds gets one drawn
// from its colours, our mark (not Omarchy's) in the accent on the background colour.
bool generateBackground(const QString& themeDir, const QString& target) {
  const QString bg = themeColor(themeDir + QStringLiteral("/colors.toml"), QStringLiteral("background"));
  const QString accent = themeColor(themeDir + QStringLiteral("/colors.toml"), QStringLiteral("accent"));
  if (bg.isEmpty() || accent.isEmpty()) return false;
  QFile svg(paths().resources + QStringLiteral("/branding/winakase-mark.svg"));
  if (!svg.open(QIODevice::ReadOnly)) return false;
  const QString text = QString::fromUtf8(svg.readAll());
  // The mark is a 90 x 90 grid of rectangles.
  static const QRegularExpression rectRe(
      QStringLiteral(R"re(<rect x="([\d.]+)" y="([\d.]+)" width="([\d.]+)" height="([\d.]+)")re"));
  QImage image(3840, 2160, QImage::Format_RGB32);
  image.fill(QColor(bg));
  QPainter painter(&image);
  const double unit = 432.0 / 90.0; // as tall as Omarchy's 432 pt glyph
  const QPointF origin(3840 / 2.0 - 45 * unit, 2160 / 2.0 - 45 * unit);
  for (auto it = rectRe.globalMatch(text); it.hasNext();) {
    const auto m = it.next();
    painter.fillRect(QRectF(origin.x() + m.captured(1).toDouble() * unit, origin.y() + m.captured(2).toDouble() * unit,
                            m.captured(3).toDouble() * unit, m.captured(4).toDouble() * unit),
                     QColor(accent));
  }
  painter.end();
  QDir().mkpath(QFileInfo(target).absolutePath());
  return image.save(target, "PNG");
}

// The wallpaper Windows shows now, copied with an extension the shell's image
// loading recognises. Empty when there is none (a solid colour, a slideshow off).
QString copyWindowsWallpaper(const QString& toDir) {
  wchar_t buf[MAX_PATH] = {};
  QString source;
  if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, buf, 0)) source = QString::fromWCharArray(buf);
  // Spotlight, slideshows and pictures from elsewhere end up here, re-encoded.
  if (source.isEmpty() || !QFileInfo::exists(source))
    source = qEnvironmentVariable("APPDATA") + QStringLiteral("/Microsoft/Windows/Themes/TranscodedWallpaper");
  QImageReader reader(source);
  const QByteArray format = reader.format();
  if (format.isEmpty() || !reader.canRead()) return {};
  QDir().mkpath(toDir);
  const QString target = toDir + QStringLiteral("/windows-wallpaper.") + QString::fromLatin1(format == "jpeg" ? QByteArray("jpg") : format);
  QFile::remove(target);
  return QFile::copy(source, target) ? target : QString();
}

// current/background names the wallpaper, a symbolic link on Omarchy. Windows lets an
// unprivileged process make one only in developer mode; a hard link (same file) else.
bool linkBackground(const QString& link, const QString& target) {
  QFile::remove(link);
  const auto l = reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(link).utf16());
  const auto t = reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(target).utf16());
  if (CreateSymbolicLinkW(l, t, SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) return true;
  if (CreateHardLinkW(l, t, nullptr)) return true;
  return QFile::copy(target, link);
}

// The folders at once, and the files to copy into them.
void planCopy(const QString& from, const QString& to, QList<std::pair<QString, QString>>& files) {
  QDir().mkpath(to);
  for (const auto& entry : QDir(from).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
    if (entry.fileName() == QLatin1String(".git")) continue;
    const QString target = to + QLatin1Char('/') + entry.fileName();
    if (entry.isDir()) planCopy(entry.absoluteFilePath(), target, files);
    else files.append({entry.absoluteFilePath(), target});
  }
}

bool copyTree(const QString& from, const QString& to) {
  if (!QDir(from).exists()) return false;
  QList<std::pair<QString, QString>> files;
  planCopy(from, to, files);
  return inParallel(files.size(), [&files = std::as_const(files)](qsizetype i) {
    QFile::remove(files[i].second);
    return QFile::copy(files[i].first, files[i].second);
  });
}

// What an update leaves behind goes while the shell already runs; what a quick exit left
// of it, at the next start.
void removeOldStages(const QString& stage) {
  std::thread([stage] {
    const QDir dir(stage);
    for (const QString& name : dir.entryList({QStringLiteral("omarchy.old-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) QDir(dir.filePath(name)).removeRecursively();
  }).detach();
}

struct QmlEntry {
  QString name;
  bool singleton = false;
  bool internal = false;
};

// Header scan only, like Quickshell's QmlScanner: pragmas before the first `{`.
QmlEntry scanQmlFile(const QFileInfo& info) {
  QmlEntry entry{info.fileName()};
  QFile file(info.absoluteFilePath());
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return entry;
  QTextStream in(&file);
  while (!in.atEnd()) {
    const QString line = in.readLine().trimmed();
    if (line == QLatin1String("pragma Singleton")) entry.singleton = true;
    else if (line == QLatin1String("//@ pragma Internal")) entry.internal = true;
    else if (line.contains(QLatin1Char('{'))) break;
  }
  return entry;
}

void synthesizeQmldirs(const QString& shellRoot) {
  static const QRegularExpression validModule(QStringLiteral("^[A-Za-z0-9_/]*$"));
  QDirIterator it(shellRoot, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  QStringList dirs{shellRoot};
  while (it.hasNext()) dirs << it.next();

  for (const auto& path : dirs) {
    QDir dir(path);
    if (dir.exists(QStringLiteral("qmldir"))) continue;
    QList<QmlEntry> entries;
    for (const auto& info : dir.entryInfoList({QStringLiteral("*.qml")}, QDir::Files)) {
      if (!info.fileName().at(0).isUpper()) continue;
      entries << scanQmlFile(info);
    }
    if (entries.isEmpty()) continue;

    QString qmldir;
    QTextStream out(&qmldir);
    const QString rel = path.mid(shellRoot.size());
    if (validModule.match(rel).hasMatch()) {
      out << "module qs" << QString(rel).replace(QLatin1Char('/'), QLatin1Char('.')) << '\n';
    }
    for (const auto& e : entries) {
      if (e.internal) out << "internal ";
      if (e.singleton) out << "singleton ";
      out << e.name.chopped(4) << " 1.0 " << e.name << '\n';
    }
    QFile file(dir.filePath(QStringLiteral("qmldir")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) file.write(qmldir.toUtf8());
  }
}

// base/winakase is the real folder, base/omarchy a junction to it. A real base/omarchy
// left by an earlier start becomes base/winakase.
bool makeJunction(const QString& link, const QString& target);

bool linkCompatDir(const QString& base) {
  const QString real = base + QStringLiteral("/winakase");
  const QString compat = base + QStringLiteral("/omarchy");
  const QFileInfo info(compat);
  if (info.exists() && !info.isJunction() && !info.isSymLink()) {
    if (QFileInfo::exists(real)) {
      qWarning("%s and %s both exist; keeping both", qPrintable(compat), qPrintable(real));
      return false;
    }
    if (!QDir().rename(compat, real)) return false;
    qInfo("stage: moved %s to %s", qPrintable(compat), qPrintable(real));
  }
  QDir().mkpath(real);
  return makeJunction(compat, real);
}

bool makeJunction(const QString& link, const QString& target) {
  if (QFileInfo::exists(link)) return true;
  // Junctions need no privilege, unlike symlinks.
  const int rc = QProcess::execute(QStringLiteral("cmd.exe"),
                                   {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                                    QDir::toNativeSeparators(link), QDir::toNativeSeparators(target)});
  return rc == 0;
}

// Winakase's agent skills, for the coding agents the user has: what Omarchy's
// omarchy-agent-skills-link does with its own, whose Linux and Hyprland instructions
// don't hold here. Copies, not links: the package's folder changes with every update.
// A skill folder carries a marker; folders without one are the user's and stay as they are.
void installAgentSkills(const QString& source, const QString& home) {
  const QDir skills(source);
  if (!skills.exists()) return;
  const QStringList names = skills.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  const QString marker = QStringLiteral(".winakase");
  int installed = 0;
  for (const char* agent : {".agents", ".claude", ".codex", ".pi/agent", ".gemini/config", ".hermes"}) {
    const QString root = home + QLatin1Char('/') + QString::fromLatin1(agent);
    if (!QFileInfo(root).isDir()) continue; // not an agent this user has
    const QDir dir(root + QStringLiteral("/skills"));
    QDir().mkpath(dir.path());
    // Ours from an earlier version that this one no longer has.
    for (const QString& name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (!names.contains(name) && QFileInfo::exists(dir.filePath(name) + QLatin1Char('/') + marker)) QDir(dir.filePath(name)).removeRecursively();
    }
    for (const QString& name : names) {
      const QString target = dir.filePath(name);
      if (QFileInfo::exists(target)) {
        if (!QFileInfo::exists(target + QLatin1Char('/') + marker)) continue;
        QDir(target).removeRecursively();
      }
      if (copyTree(skills.filePath(name), target)) {
        QFile f(target + QLatin1Char('/') + marker);
        if (f.open(QIODevice::WriteOnly)) f.write("Installed by Winakase on every start; edits are overwritten.\n");
        installed++;
      }
    }
  }
  if (installed) qInfo("agents: %d skill folder(s) installed", installed);
}

} // namespace

bool linkWallpaper(const QString& link, const QString& target) { return linkBackground(link, target); }

bool drawBackground(const QString& themeDir, const QString& target) { return generateBackground(themeDir, target); }

bool drawThumbnail(const QString& image, const QString& target, const QSize& size) {
  QImageReader reader(image);
  reader.setDecideFormatFromContent(true); // whatever the name says
  reader.setAutoTransform(true);
  const QImage whole = reader.read();
  if (whole.isNull() || size.isEmpty()) return false;
  const QImage scaled = whole.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
  return scaled.copy(QRect(QPoint((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2), size))
      .convertToFormat(QImage::Format_RGB32)
      .save(target, "JPG", 82);
}

bool prepareStage(const QString& omarchySource, bool restage, StagePaths& out) {
  out.sandbox = paths().data;
  const QString stage = out.sandbox + QStringLiteral("/stage");
  out.omarchy = stage + QStringLiteral("/omarchy");
  out.shell = out.omarchy + QStringLiteral("/shell");
  out.imports = stage + QStringLiteral("/imports");
  out.home = paths().home;

  // What was staged: Winakase's version and Omarchy's. A new installed build brings
  // a new Omarchy; a checkout is restaged by hand (--restage), as it is edited live.
  QString omarchyVersion;
  if (QFile v(omarchySource + QStringLiteral("/version")); v.open(QIODevice::ReadOnly)) omarchyVersion = QString::fromUtf8(v.readAll()).trimmed();
  const QString stampFile = stage + QStringLiteral("/stamp");
  const QString stamp = paths().version + QLatin1Char(' ') + omarchyVersion;
  if (paths().installed && QFileInfo::exists(out.shell + QStringLiteral("/shell.qml"))) {
    QFile f(stampFile);
    if (!f.open(QIODevice::ReadOnly) || QString::fromUtf8(f.readAll()).trimmed() != stamp) {
      qInfo("stage: Winakase or Omarchy changed: restaging");
      restage = true;
    }
  }
  if (restage) {
    // rmdir on a junction removes the link only; never recurse through it.
    QDir().rmdir(out.imports + QStringLiteral("/qs"));
    if (!QDir().rename(out.omarchy, out.omarchy + QStringLiteral(".old-") + QString::number(GetTickCount64()))) QDir(out.omarchy).removeRecursively();
  }
  std::optional<UnpackingNotice> notice;
  QElapsedTimer time;
  time.start();
  if (!QFileInfo::exists(out.shell + QStringLiteral("/shell.qml"))) {
    if (paths().installed && QGuiApplication::platformName() != QLatin1String("offscreen")) notice.emplace();
    qInfo("staging %s -> %s", qPrintable(omarchySource), qPrintable(out.omarchy));
    if (!copyTree(omarchySource, out.omarchy)) {
      qCritical("failed to copy Omarchy checkout from %s", qPrintable(omarchySource));
      return false;
    }
    synthesizeQmldirs(out.shell);
    // A checkout on Windows has CR LF; bash takes the CR for a part of the line.
    for (QDirIterator it(out.omarchy, {QStringLiteral("*.sh"), QStringLiteral("*.toml"), QStringLiteral("*.tpl")}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
      QFile f(it.next());
      if (!f.open(QIODevice::ReadOnly)) continue;
      QByteArray text = f.readAll();
      if (!text.contains("\r\n")) continue;
      text.replace("\r\n", "\n");
      f.close();
      if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) continue;
      f.write(text);
    }
    if (QFile f(stampFile); f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write((stamp + QLatin1Char('\n')).toUtf8());
  }

  // Our branding replaces Omarchy's marks (its logo and wordmark are not ours to ship).
  // Applied on every start so edits under branding/overlay show up without --restage.
  const QString overlay = paths().resources + QStringLiteral("/branding/overlay");
  if (QFileInfo::exists(overlay) && !copyTree(overlay, out.omarchy)) qWarning("failed to apply branding overlay");
  // Winakase's Windows content in Omarchy's places: the menu, built on winget, Windows
  // Settings and the rest of what Windows has (windows/overlay).
  const QString windowsOverlay = paths().resources + QStringLiteral("/windows/overlay");
  if (QFileInfo::exists(windowsOverlay) && !copyTree(windowsOverlay, out.omarchy)) qWarning("failed to apply Windows overlay");

  if (!prepareCommands(omarchySource, stage + QStringLiteral("/bin"))) qWarning("failed to prepare the commands");
  // Some of Omarchy's scripts call others by path, in OMARCHY_PATH/bin: the same ones there.
  // Not the ones that only say they don't work: the originals are read, too (the agents'
  // usage collectors, in Python).
  const QDir commands(stage + QStringLiteral("/bin"));
  const auto textOf = [](const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  };
  if (textOf(commands.filePath(QStringLiteral(".stamp"))) != textOf(out.omarchy + QStringLiteral("/bin/.stamp"))) {
    const QStringList names = commands.entryList(QDir::Files | QDir::Hidden);
    inParallel(names.size(), [&](qsizetype i) {
      if (names[i] == QLatin1String(".stamp")) return true; // last, below
      const QByteArray text = textOf(commands.filePath(names[i]));
      if (text.endsWith(">&2\nexit 127\n")) return true;
      QFile f(out.omarchy + QStringLiteral("/bin/") + names[i]);
      if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(text) != text.size()) qWarning("cannot put %s in Omarchy's place", qPrintable(names[i]));
      return true;
    });
    if (QFile f(out.omarchy + QStringLiteral("/bin/.stamp")); f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(textOf(commands.filePath(QStringLiteral(".stamp"))));
  }
  if (time.elapsed() > 1000) qInfo("stage: ready in %.1f s", double(time.elapsed()) / 1000);
  removeOldStages(stage);

  // Winakase's defaults where they differ from Omarchy's: an opaque bar (Omarchy's
  // default is none, see-through). Only the defaults: a user's own shell.json wins.
  {
    const QString defaults = out.omarchy + QStringLiteral("/config/omarchy/shell.json");
    QFile f(defaults);
    if (f.open(QIODevice::ReadOnly)) {
      QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
      f.close();
      QJsonObject root = doc.object();
      QJsonObject bar = root.value(QStringLiteral("bar")).toObject();
      if (!root.isEmpty() && bar.value(QStringLiteral("background")).toString() != QLatin1String("opaque")) {
        bar.insert(QStringLiteral("background"), QStringLiteral("opaque"));
        root.insert(QStringLiteral("bar"), bar);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
      }
    }
  }

  QDir().mkpath(out.imports);
  if (!makeJunction(out.imports + QStringLiteral("/qs"), out.shell)) {
    qCritical("failed to create qs junction");
    return false;
  }

  // The settings and state are Winakase's own: .config/winakase and .local/state/winakase.
  // Omarchy's plugins, run unmodified, look under .../omarchy, which is a junction to them.
  for (const char* base : {"/.config", "/.local/state"}) {
    if (!linkCompatDir(out.home + QLatin1String(base))) qWarning("cannot link %s/omarchy to winakase", base);
  }

  // Sandboxed HOME with the theme Omarchy's installer would have put in place.
  const QString themeDir = out.home + QStringLiteral("/.local/state/omarchy/current/theme");
  if (!QFileInfo::exists(themeDir + QStringLiteral("/colors.toml"))) {
    copyTree(out.omarchy + QStringLiteral("/themes/tokyo-night"), themeDir);
  }
  // A wallpaper: the one Windows shows (as one of the user's backgrounds for this theme,
  // which Omarchy's picker offers too), else the theme's first, else one drawn from its
  // colours. A wallpaper picked in the shell is kept.
  {
    const QString link = out.home + QStringLiteral("/.local/state/omarchy/current/background");
    const QString current = QFileInfo(link).canonicalFilePath();
    const bool ours = current.isEmpty() || current.contains(QLatin1String("/windows-wallpaper."));
    QString themeName = QStringLiteral("tokyo-night");
    if (QFile f(out.home + QStringLiteral("/.local/state/winakase/current/theme.name")); f.open(QIODevice::ReadOnly)) {
      const QString n = QString::fromUtf8(f.readAll()).trimmed();
      if (!n.isEmpty()) themeName = n;
    }
    QString image = ours ? copyWindowsWallpaper(out.home + QStringLiteral("/.config/omarchy/backgrounds/") + themeName) : current;
    if (image.isEmpty()) {
      const QStringList images = QDir(themeDir + QStringLiteral("/backgrounds"))
                                     .entryList({QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.png"), QStringLiteral("*.webp")}, QDir::Files, QDir::Name);
      for (const QString& name : images) {
        if (name != QLatin1String("winakase.png")) {
          image = themeDir + QStringLiteral("/backgrounds/") + name;
          break;
        }
      }
    }
    if (image.isEmpty()) {
      image = themeDir + QStringLiteral("/backgrounds/winakase.png");
      if (!QFileInfo::exists(image) && !generateBackground(themeDir, image)) image.clear();
    }
    if (ours && !image.isEmpty() && QFileInfo(image).canonicalFilePath() != current && !linkBackground(link, image))
      qWarning("no wallpaper: cannot set up %s", qPrintable(link));
  }
  // The theme's name beside it, as omarchy-theme-set writes it.
  const QString themeName = out.home + QStringLiteral("/.local/state/winakase/current/theme.name");
  if (!QFileInfo::exists(themeName)) {
    QFile f(themeName);
    if (f.open(QIODevice::WriteOnly)) f.write("tokyo-night\n");
  }
  const QString plugins = out.home + QStringLiteral("/.config/omarchy/plugins");
  QDir().mkpath(plugins);
  // Winakase's own bar widgets, as third-party plugins (Omarchy's stay unmodified),
  // refreshed on every start like the branding.
  const QDir ours(paths().resources + QStringLiteral("/plugins"));
  for (const QString& id : ours.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (!copyTree(ours.filePath(id), plugins + QLatin1Char('/') + id)) qWarning("failed to install plugin %s", qPrintable(id));
  }
  installAgentSkills(paths().resources + QStringLiteral("/windows/agents/skills"), out.home);
  // The tray as a menu: on Windows the notification area holds a dozen apps, and a row
  // of their icons on the bar is clutter. Swapped once; the user's layout is theirs after.
  const QString shellJson = out.home + QStringLiteral("/.config/omarchy/shell.json");
  // A first start: the settings from Omarchy's defaults (Winakase's, see above), in
  // place before the shell loads. Without the file, Omarchy writes it while the bar
  // is being built and the bar's widgets lose their link to it: their panels open
  // at the screen's left edge instead of under them, until the next start.
  if (!QFileInfo::exists(shellJson) && !QFile::copy(out.omarchy + QStringLiteral("/config/omarchy/shell.json"), shellJson))
    qWarning("cannot seed %s", qPrintable(shellJson));
  QFile(shellJson).setPermissions(QFile(shellJson).permissions() | QFileDevice::WriteOwner);
  QFile config(shellJson);
  if (config.open(QIODevice::ReadOnly)) {
    QByteArray text = config.readAll();
    config.close();
    if (!text.contains("\"winakase.tray\"") && text.contains("\"id\": \"omarchy.tray\"")) {
      text.replace("\"id\": \"omarchy.tray\"", "\"id\": \"winakase.tray\"");
      if (config.open(QIODevice::WriteOnly | QIODevice::Truncate)) config.write(text);
      qInfo("bar: tray menu in place of the tray");
    }
  }
  return true;
}

} // namespace winakase
