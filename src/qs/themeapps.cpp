#include "themeapps.h"

#include "../jsonc.h"
#include "fonts.h"
#include "commands.h"
#include "io.h"

#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

#include <thread>

#include <windows.h>

namespace winakase::qs::themeapps {
namespace {

QString state(const QString& name) { return nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.local/state/omarchy/") + name; }
bool testing() { return !qEnvironmentVariableIsEmpty("WINAKASE_INSTANCE"); }
// A test shell must not reach the user's own apps: theirs are in its home.
QString folder(const char* variable) {
  return testing() ? nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/windows/") + QLatin1String(variable) : QDir::fromNativeSeparators(qEnvironmentVariable(variable));
}
QString flag(const QString& app) { return state(QStringLiteral("toggles/skip-%1-theme-changes").arg(app)); } // Omarchy's name for vscode's

QByteArray read(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString& path, const QByteArray& text) {
  const QString real = QFileInfo(path).isSymLink() ? QFileInfo(path).canonicalFilePath() : path;
  QDir().mkpath(QFileInfo(real).path());
  QSaveFile file(real);
  return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit();
}

// Windows doesn't delete a folder marked read-only, not even an empty one, and OneDrive marks
// every folder it keeps.
bool removeFolder(const QString& path) {
  if (!QFileInfo::exists(path)) return true;
  QStringList folders{path};
  for (QDirIterator it(path, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDirIterator::Subdirectories); it.hasNext();) folders << it.next();
  for (const QString& folder : std::as_const(folders)) {
    const std::wstring name = QDir::toNativeSeparators(folder).toStdWString();
    if (const DWORD is = GetFileAttributesW(name.c_str()); is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(name.c_str(), is & ~FILE_ATTRIBUTE_READONLY);
  }
  if (QDir(path).removeRecursively()) return true;
  qWarning("theme: cannot remove %s", qPrintable(QDir::toNativeSeparators(path)));
  return false;
}

// ---------------------------------------------------------------- how things were

QJsonObject saved() { return QJsonDocument::fromJson(read(state(QStringLiteral("theme-apps.json")))).object(); }

bool save(const QString& key, const QJsonValue& value) {
  QJsonObject all = saved();
  if (value.isUndefined()) all.remove(key);
  else all.insert(key, value);
  return write(state(QStringLiteral("theme-apps.json")), QJsonDocument(all).toJson());
}

struct Theme {
  QString name;
  QHash<QString, QString> colors;
  bool light() const { return colors.value(QStringLiteral("mode")) == QLatin1String("light"); }
  QString color(const char* key, const char* other) const { return colors.value(QLatin1String(key), colors.value(QLatin1String(other))); }
};

Theme current() {
  Theme theme;
  theme.name = QString::fromUtf8(read(state(QStringLiteral("current/theme.name")))).trimmed();
  static const QRegularExpression line(QStringLiteral(R"re(^\s*(\w+)\s*=\s*"([^"]*)")re"), QRegularExpression::MultilineOption);
  for (auto it = line.globalMatch(QString::fromUtf8(read(state(QStringLiteral("current/theme/colors.toml"))))); it.hasNext();) {
    const auto m = it.next();
    theme.colors.insert(m.captured(1), m.captured(2));
  }
  static const QRegularExpression hex(QStringLiteral("^#[0-9a-fA-F]{6}$"));
  for (auto it = theme.colors.begin(); it != theme.colors.end();)
    it = it.key() == QLatin1String("mode") || hex.match(it.value()).hasMatch() ? std::next(it) : theme.colors.erase(it);
  return theme;
}

// ---------------------------------------------------------------- Windows

constexpr const wchar_t* kPersonalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr const wchar_t* kDesktop = L"Control Panel\\Desktop";

int number(const wchar_t* key, const wchar_t* name, int fallback) {
  DWORD value = 0, size = sizeof(value);
  return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS ? int(value) : fallback;
}

void setNumber(const wchar_t* key, const wchar_t* name, int value) {
  const DWORD v = DWORD(value);
  if (value < 0) RegDeleteKeyValueW(HKEY_CURRENT_USER, key, name); // it wasn't there
  else RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &v, sizeof(v));
}

// Whether the wallpaper chooses the accent: "0" or "1", as text. Empty: it isn't there.
QString autoColor() {
  wchar_t text[16] = {};
  DWORD size = sizeof(text);
  return RegGetValueW(HKEY_CURRENT_USER, kDesktop, L"AutoColorization", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS ? QString::fromWCharArray(text) : QString();
}
void setAutoColor(const QString& value) {
  const std::wstring text = value.toStdWString();
  if (value.isEmpty()) RegDeleteKeyValueW(HKEY_CURRENT_USER, kDesktop, L"AutoColorization");
  else RegSetKeyValueW(HKEY_CURRENT_USER, kDesktop, L"AutoColorization", REG_SZ, text.c_str(), DWORD((text.size() + 1) * sizeof(wchar_t)));
}

// Windows has no public call for its accent. This is the one its own Settings make.
struct ColorPreference {
  COLORREF start, accent;
};
using GetPreference = HRESULT(WINAPI*)(ColorPreference*, BOOL);
using SetPreference = HRESULT(WINAPI*)(const ColorPreference*, BOOL);
FARPROC uxtheme(int ordinal) {
  static const HMODULE module = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return module ? GetProcAddress(module, MAKEINTRESOURCEA(ordinal)) : nullptr;
}
bool preference(ColorPreference& p) {
  const auto get = reinterpret_cast<GetPreference>(uxtheme(120));
  return get && SUCCEEDED(get(&p, FALSE));
}
bool setPreference(const ColorPreference& p) {
  const auto set = reinterpret_cast<SetPreference>(uxtheme(122));
  return set && SUCCEEDED(set(&p, TRUE));
}

void tellWindows(bool wait = false) {
  std::thread teller([] { // a window that hangs must not hold the shell
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 1000, nullptr);
  });
  if (wait) teller.join();
  else teller.detach();
}

bool applyWindows(const Theme& theme, QString& error) {
  if (testing()) return true;
  ColorPreference before{};
  const bool accent = preference(before);
  if (!saved().contains(QStringLiteral("windows"))) {
    QJsonObject was{{QStringLiteral("apps"), number(kPersonalize, L"AppsUseLightTheme", -1)}, {QStringLiteral("system"), number(kPersonalize, L"SystemUsesLightTheme", -1)},
                    {QStringLiteral("auto"), autoColor()}};
    if (accent) {
      was.insert(QStringLiteral("start"), qint64(before.start));
      was.insert(QStringLiteral("accent"), qint64(before.accent));
    }
    if (!save(QStringLiteral("windows"), was)) {
      error = QStringLiteral("cannot keep Windows' present colours, so they stay");
      return false;
    }
  }
  setNumber(kPersonalize, L"AppsUseLightTheme", theme.light() ? 1 : 0);
  setNumber(kPersonalize, L"SystemUsesLightTheme", theme.light() ? 1 : 0);
  const QString hex = theme.colors.value(QStringLiteral("accent"));
  if (accent && !hex.isEmpty()) {
    const uint rgb = hex.mid(1).toUInt(nullptr, 16);
    const COLORREF color = 0xff000000 | RGB((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
    setAutoColor(QStringLiteral("0")); // or the wallpaper chooses the accent
    if (!setPreference({color, color})) qWarning("theme: Windows did not take the accent");
  }
  tellWindows();
  return true;
}

bool restoreWindows(QString&) {
  const QJsonObject was = saved().value(QStringLiteral("windows")).toObject();
  if (was.isEmpty() || testing()) return true;
  setNumber(kPersonalize, L"AppsUseLightTheme", was.value(QStringLiteral("apps")).toInt(-1));
  setNumber(kPersonalize, L"SystemUsesLightTheme", was.value(QStringLiteral("system")).toInt(-1));
  if (was.contains(QStringLiteral("accent")))
    setPreference({COLORREF(was.value(QStringLiteral("start")).toInteger()), COLORREF(was.value(QStringLiteral("accent")).toInteger())});
  setAutoColor(was.value(QStringLiteral("auto")).toString());
  tellWindows();
  return true;
}

// ---------------------------------------------------------------- one value in a settings file

QString json(const QString& s) {
  const QByteArray text = QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact);
  return QString::fromUtf8(text.mid(1, text.size() - 2));
}

// Sets it, and keeps what was there the first time, by the file's name.
bool setValue(const QString& app, const QString& file, const QStringList& path, const QString& value, QString& error) {
  QString text = QString::fromUtf8(read(file)), was;
  if (text.trimmed().isEmpty()) text = QStringLiteral("{\n}\n");
  if (!jsonc::get(text, path, was)) {
    error = QStringLiteral("%1 can't be read, so it stays as it is").arg(QDir::toNativeSeparators(file));
    return false;
  }
  QJsonObject before = saved().value(app).toObject();
  if (!before.contains(file)) {
    before.insert(file, was);
    if (!save(app, before)) {
      error = QStringLiteral("cannot keep the present settings of %1, so they stay").arg(app);
      return false;
    }
  }
  if (was == value) return true;
  if (!jsonc::set(text, path, value) || !write(file, text.toUtf8())) {
    error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(file));
    return false;
  }
  return true;
}

// Back to what was there, unless the user has chosen something else since.
bool restoreValues(const QString& app, const QStringList& path, const QString& ours, QString& error) {
  const QJsonObject before = saved().value(app).toObject();
  bool ok = true;
  for (auto it = before.begin(); it != before.end(); ++it) {
    QString text = QString::fromUtf8(read(it.key())), now;
    if (!jsonc::get(text, path, now) || !now.startsWith(QLatin1Char('"') + ours)) continue;
    const QString was = it.value().toString();
    if ((was.isEmpty() ? jsonc::remove(text, path) : jsonc::set(text, path, was)) && write(it.key(), text.toUtf8())) continue;
    error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(it.key()));
    ok = false;
  }
  return ok;
}

// ---------------------------------------------------------------- Windows Terminal

const QStringList kScheme{QStringLiteral("profiles"), QStringLiteral("defaults"), QStringLiteral("colorScheme")};
QString fragment() { return folder("LOCALAPPDATA") + QStringLiteral("/Microsoft/Windows Terminal/Fragments/Winakase/theme.json"); }

const QStringList kFace{QStringLiteral("profiles"), QStringLiteral("defaults"), QStringLiteral("font"), QStringLiteral("face")};
const QString kFont = QStringLiteral("terminal-font");

QStringList terminalSettings() {
  QStringList files;
  for (const char* place : {"/Packages/Microsoft.WindowsTerminal_8wekyb3d8bbwe/LocalState", "/Packages/Microsoft.WindowsTerminalPreview_8wekyb3d8bbwe/LocalState",
                            "/Microsoft/Windows Terminal"})
    if (const QString file = folder("LOCALAPPDATA") + QLatin1String(place) + QStringLiteral("/settings.json"); QFileInfo::exists(file)) files << file;
  return files;
}

bool applyTerminal(const Theme& theme, QString& error) {
  const QStringList files = terminalSettings();
  if (files.isEmpty()) return true;
  // As Omarchy's own terminal templates have it. The scheme goes into a fragment, Windows
  // Terminal's way for other programs to add one; its settings only name it.
  const QString name = QStringLiteral("Winakase ") + theme.name;
  QJsonObject scheme{{QStringLiteral("name"), name}};
  const struct { const char *key, *color, *other; } map[] = {
      {"background", "background", "background"}, {"foreground", "foreground", "foreground"}, {"cursorColor", "bright_foreground", "foreground"},
      {"selectionBackground", "selection", "muted"}, {"black", "background", "background"}, {"red", "red", "red"}, {"green", "green", "green"},
      {"yellow", "yellow", "yellow"}, {"blue", "blue", "blue"}, {"purple", "magenta", "magenta"}, {"cyan", "cyan", "cyan"}, {"white", "foreground", "foreground"},
      {"brightBlack", "muted", "muted"}, {"brightRed", "bright_red", "red"}, {"brightGreen", "bright_green", "green"}, {"brightYellow", "bright_yellow", "yellow"},
      {"brightBlue", "bright_blue", "blue"}, {"brightPurple", "bright_magenta", "magenta"}, {"brightCyan", "bright_cyan", "cyan"},
      {"brightWhite", "bright_foreground", "foreground"}};
  for (const auto& m : map) {
    const QString color = theme.color(m.color, m.other);
    if (color.isEmpty()) {
      error = QStringLiteral("the theme has no colour %1").arg(QLatin1String(m.color));
      return false;
    }
    scheme.insert(QLatin1String(m.key), color);
  }
  if (!write(fragment(), QJsonDocument(QJsonObject{{QStringLiteral("schemes"), QJsonArray{scheme}}}).toJson())) {
    error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(fragment()));
    return false;
  }
  bool ok = true;
  for (const QString& file : files) ok &= setValue(QStringLiteral("terminal"), file, kScheme, json(name), error);
  return ok;
}

bool restoreTerminal(QString& error) {
  if (!restoreValues(QStringLiteral("terminal"), kScheme, QStringLiteral("Winakase "), error)) return false;
  if (!restoreValues(kFont, kFace, fonts::monospace() + QLatin1Char('"'), error) || !save(kFont, QJsonValue(QJsonValue::Undefined))) return false;
  QFile::remove(fragment());
  QDir().rmdir(QFileInfo(fragment()).path());
  return true;
}

// ---------------------------------------------------------------- VS Code

const QStringList kColorTheme{QStringLiteral("workbench.colorTheme")};
struct Editor {
  const char *settings, *extensions;
};
constexpr Editor kEditors[] = {{"Code", ".vscode"}, {"Code - Insiders", ".vscode-insiders"}, {"VSCodium", ".vscode-oss"}, {"Cursor", ".cursor"}};
constexpr const char* kExtension = "winakase.theme-1.0.0";

// A colour theme comes only as an extension. An open editor follows the file by itself.
bool installExtension(const QString& extensions, QString& error) {
  const QString dir = extensions + QLatin1Char('/') + QLatin1String(kExtension);
  const QByteArray colors = read(state(QStringLiteral("current/theme/vscode-theme.json")));
  if (colors.isEmpty()) {
    error = QStringLiteral("the theme has no colours for VS Code: set it again");
    return false;
  }
  const auto theme = [](const char* label, const char* base) {
    return QJsonObject{{QStringLiteral("label"), QLatin1String(label)}, {QStringLiteral("uiTheme"), QLatin1String(base)},
                       {QStringLiteral("path"), QStringLiteral("./themes/winakase-color-theme.json")}, {QStringLiteral("_watch"), true}};
  };
  const QJsonObject package{{QStringLiteral("name"), QStringLiteral("theme")}, {QStringLiteral("displayName"), QStringLiteral("Winakase")},
                            {QStringLiteral("description"), QStringLiteral("The colours of the current Winakase theme")}, {QStringLiteral("publisher"), QStringLiteral("winakase")},
                            {QStringLiteral("version"), QStringLiteral("1.0.0")}, {QStringLiteral("engines"), QJsonObject{{QStringLiteral("vscode"), QStringLiteral("^1.70.0")}}},
                            {QStringLiteral("categories"), QJsonArray{QStringLiteral("Themes")}},
                            {QStringLiteral("contributes"), QJsonObject{{QStringLiteral("themes"), QJsonArray{theme("Winakase", "vs-dark"), theme("Winakase Light", "vs")}}}}};
  if (!write(dir + QStringLiteral("/themes/winakase-color-theme.json"), colors) || !write(dir + QStringLiteral("/package.json"), QJsonDocument(package).toJson())) {
    error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(dir));
    return false;
  }
  // The editor's list of what is installed; it makes the list itself where there is none.
  const QString list = extensions + QStringLiteral("/extensions.json");
  if (!QFileInfo::exists(list)) return true;
  const QJsonDocument document = QJsonDocument::fromJson(read(list));
  if (!document.isArray()) {
    error = QStringLiteral("%1 can't be read, so it stays as it is").arg(QDir::toNativeSeparators(list));
    return false;
  }
  QJsonArray installed = document.array();
  for (const auto& e : std::as_const(installed))
    if (e.toObject().value(QStringLiteral("relativeLocation")).toString() == QLatin1String(kExtension)) return true;
  QString path = dir;
  path[0] = path[0].toLower(); // c:/..., as VS Code writes it
  installed.append(QJsonObject{{QStringLiteral("identifier"), QJsonObject{{QStringLiteral("id"), QStringLiteral("winakase.theme")}}},
                               {QStringLiteral("version"), QStringLiteral("1.0.0")},
                               {QStringLiteral("location"), QJsonObject{{QStringLiteral("$mid"), 1}, {QStringLiteral("path"), QLatin1Char('/') + path}, {QStringLiteral("scheme"), QStringLiteral("file")}}},
                               {QStringLiteral("relativeLocation"), QLatin1String(kExtension)}});
  if (write(list, QJsonDocument(installed).toJson(QJsonDocument::Compact))) return true;
  error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(list));
  return false;
}

bool applyEditors(const Theme& theme, QString& error) {
  bool ok = true;
  for (const Editor& e : kEditors) {
    const QString user = folder("APPDATA") + QLatin1Char('/') + QLatin1String(e.settings) + QStringLiteral("/User");
    const QString extensions = folder("USERPROFILE") + QLatin1Char('/') + QLatin1String(e.extensions) + QStringLiteral("/extensions");
    if (!QFileInfo::exists(user) || !QFileInfo::exists(extensions)) continue;
    ok &= installExtension(extensions, error) &&
          setValue(QStringLiteral("vscode"), user + QStringLiteral("/settings.json"), kColorTheme, theme.light() ? QStringLiteral("\"Winakase Light\"") : QStringLiteral("\"Winakase\""), error);
  }
  return ok;
}

bool restoreEditors(QString& error) {
  if (!restoreValues(QStringLiteral("vscode"), kColorTheme, QStringLiteral("Winakase"), error)) return false;
  for (const Editor& e : kEditors) {
    const QString extensions = folder("USERPROFILE") + QLatin1Char('/') + QLatin1String(e.extensions) + QStringLiteral("/extensions");
    const QString list = extensions + QStringLiteral("/extensions.json");
    const QJsonDocument document = QJsonDocument::fromJson(read(list));
    QJsonArray left;
    for (const auto& x : document.array())
      if (x.toObject().value(QStringLiteral("relativeLocation")).toString() != QLatin1String(kExtension)) left.append(x);
    if (document.isArray() && left.size() != document.array().size()) write(list, QJsonDocument(left).toJson(QJsonDocument::Compact));
    removeFolder(extensions + QLatin1Char('/') + QLatin1String(kExtension));
  }
  return true;
}

// ---------------------------------------------------------------- Zed

const QStringList kZedTheme{QStringLiteral("theme")};
QString zedFolder() { return folder("APPDATA") + QStringLiteral("/Zed"); }
QString zedTheme() { return zedFolder() + QStringLiteral("/themes/winakase.json"); }

// Zed takes themes from a folder and follows them there. The colours go where Omarchy's
// theme for VS Code has them.
QJsonObject zedStyle(const Theme& t) {
  const auto c = [&t](const char* key, const char* other = "foreground", const char* alpha = "ff") { return QString(t.color(key, other) + QLatin1String(alpha)); };
  QJsonObject style;
  const struct { const char *color, *other, *alpha; std::initializer_list<const char*> keys; } groups[] = {
      {"background", "background", "ff", {"background", "surface.background", "elevated_surface.background", "status_bar.background", "title_bar.background",
                                          "title_bar.inactive_background", "toolbar.background", "tab_bar.background", "tab.inactive_background", "tab.active_background",
                                          "panel.background", "editor.background", "editor.gutter.background", "editor.subheader.background", "terminal.background",
                                          "terminal.ansi.black", "scrollbar.track.border", "element.disabled"}},
      {"background", "background", "00", {"border.transparent", "ghost_element.background", "ghost_element.disabled", "scrollbar.track.background"}},
      {"foreground", "foreground", "ff", {"text", "icon", "editor.foreground", "editor.active_line_number", "terminal.foreground", "terminal.ansi.white"}},
      {"bright_foreground", "foreground", "ff", {"terminal.bright_foreground", "terminal.ansi.bright_white"}},
      {"dark_foreground", "muted", "ff", {"text.muted", "text.placeholder", "text.disabled", "icon.muted", "icon.disabled", "icon.placeholder", "editor.line_number",
                                          "editor.hover_line_number", "terminal.dim_foreground", "hidden", "ignored", "hint", "predictive", "unreachable"}},
      {"muted", "foreground", "ff", {"border", "border.disabled", "terminal.ansi.bright_black", "editor.invisible", "hidden.border", "ignored.border", "hint.border",
                                     "predictive.border", "unreachable.border"}},
      {"muted", "foreground", "80", {"border.variant", "element.active", "element.selected", "scrollbar.thumb.hover_background"}},
      {"muted", "foreground", "40", {"element.background", "element.hover", "editor.active_line.background", "editor.highlighted_line.background", "editor.wrap_guide",
                                     "editor.active_wrap_guide", "scrollbar.thumb.background", "scrollbar.thumb.border", "hidden.background", "ignored.background",
                                     "hint.background", "predictive.background", "unreachable.background"}},
      {"accent", "blue", "ff", {"border.focused", "border.selected", "text.accent", "icon.accent", "link_text.hover"}},
      {"accent", "blue", "30", {"ghost_element.active", "ghost_element.selected", "drop_target.background", "search.match_background",
                                "editor.document_highlight.read_background", "editor.document_highlight.write_background"}},
      {"accent", "blue", "20", {"ghost_element.hover"}},
      {"yellow", "yellow", "60", {"search.active_match_background"}},
      {"green", "green", "20", {"version_control.conflict_marker.ours"}},
      {"blue", "blue", "20", {"version_control.conflict_marker.theirs"}},
      {"green", "green", "40", {"version_control.word_added"}},
      {"red", "red", "40", {"version_control.word_deleted"}},
      {"green", "green", "ff", {"version_control.added"}},
      {"yellow", "yellow", "ff", {"version_control.modified"}},
      {"red", "red", "ff", {"version_control.deleted"}}};
  for (const auto& g : groups)
    for (const char* key : g.keys) style.insert(QLatin1String(key), c(g.color, g.other, g.alpha));
  for (const char* color : {"red", "green", "yellow", "blue", "magenta", "cyan"}) {
    const QByteArray bright = QByteArray("bright_") + color;
    style.insert(QStringLiteral("terminal.ansi.") + QLatin1String(color), c(color));
    style.insert(QStringLiteral("terminal.ansi.") + QLatin1String(bright), c(bright.constData(), color));
  }
  const struct { const char *status, *color; } statuses[] = {{"conflict", "yellow"}, {"created", "green"}, {"deleted", "red"}, {"error", "red"}, {"info", "blue"},
                                                             {"modified", "yellow"}, {"renamed", "blue"}, {"success", "green"}, {"warning", "yellow"}};
  for (const auto& s : statuses) {
    const QString name = QLatin1String(s.status);
    style.insert(name, c(s.color));
    style.insert(name + QStringLiteral(".background"), c(s.color, s.color, "20"));
    style.insert(name + QStringLiteral(".border"), c(s.color, s.color, "60"));
  }
  QJsonArray players; // the first is the user's own cursor
  for (const char* color : {"bright_foreground", "magenta", "orange", "cyan", "green", "yellow", "red", "blue"}) {
    const bool own = players.isEmpty();
    players.append(QJsonObject{{QStringLiteral("cursor"), c(color)}, {QStringLiteral("background"), c(color)},
                               {QStringLiteral("selection"), own ? c("selection", "muted") : c(color, "foreground", "40")}});
  }
  style.insert(QStringLiteral("players"), players);

  QJsonObject syntax;
  const struct { const char *color, *other; std::initializer_list<const char*> names; } code[] = {
      {"muted", "foreground", {"comment", "comment.doc"}},
      {"dark_foreground", "muted", {"hint", "predictive"}},
      {"foreground", "foreground", {"variable", "primary", "embedded", "punctuation", "punctuation.bracket", "punctuation.delimiter"}},
      {"cyan", "blue", {"property", "variable.parameter", "attribute", "link_uri"}},
      {"blue", "blue", {"function", "constructor", "namespace", "label", "link_text", "title", "variant"}},
      {"yellow", "yellow", {"type", "enum", "selector"}},
      {"orange", "yellow", {"number", "boolean", "constant", "emphasis.strong"}},
      {"green", "green", {"string", "text.literal", "diff.plus"}},
      {"bright_cyan", "cyan", {"string.escape", "string.regex", "string.special", "string.special.symbol"}},
      {"bright_blue", "blue", {"operator", "punctuation.special", "selector.pseudo"}},
      {"bright_magenta", "magenta", {"keyword", "preproc"}},
      {"red", "red", {"tag", "variable.special", "punctuation.list_marker", "punctuation.markup", "diff.minus"}},
      {"accent", "blue", {"emphasis"}}};
  for (const auto& s : code)
    for (const char* name : s.names) syntax.insert(QLatin1String(name), QJsonObject{{QStringLiteral("color"), c(s.color, s.other)}});
  for (const char* name : {"comment", "comment.doc", "predictive", "emphasis"}) {
    QJsonObject slanted = syntax.value(QLatin1String(name)).toObject();
    slanted.insert(QStringLiteral("font_style"), QStringLiteral("italic"));
    syntax.insert(QLatin1String(name), slanted);
  }
  QJsonObject strong = syntax.value(QStringLiteral("emphasis.strong")).toObject();
  strong.insert(QStringLiteral("font_weight"), 700);
  syntax.insert(QStringLiteral("emphasis.strong"), strong);
  style.insert(QStringLiteral("syntax"), syntax);
  return style;
}

bool applyZed(const Theme& theme, QString& error) {
  if (!QFileInfo::exists(zedFolder())) return true;
  for (const char* color : {"background", "foreground", "muted", "red", "green", "yellow", "blue", "magenta", "cyan"})
    if (theme.color(color, color).isEmpty()) {
      error = QStringLiteral("the theme has no colour %1").arg(QLatin1String(color));
      return false;
    }
  const QJsonObject one{{QStringLiteral("name"), QStringLiteral("Winakase")}, {QStringLiteral("appearance"), theme.light() ? QStringLiteral("light") : QStringLiteral("dark")},
                        {QStringLiteral("style"), zedStyle(theme)}};
  const QJsonObject all{{QStringLiteral("$schema"), QStringLiteral("https://zed.dev/schema/themes/v0.2.0.json")}, {QStringLiteral("name"), QStringLiteral("Winakase")},
                        {QStringLiteral("author"), QStringLiteral("Winakase")}, {QStringLiteral("themes"), QJsonArray{one}}};
  if (!write(zedTheme(), QJsonDocument(all).toJson())) {
    error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(zedTheme()));
    return false;
  }
  return setValue(QStringLiteral("zed"), zedFolder() + QStringLiteral("/settings.json"), kZedTheme, QStringLiteral("\"Winakase\""), error);
}

bool restoreZed(QString& error) {
  if (!restoreValues(QStringLiteral("zed"), kZedTheme, QStringLiteral("Winakase\""), error)) return false;
  QFile::remove(zedTheme());
  return true;
}

// ---------------------------------------------------------------- Obsidian

const QStringList kCssTheme{QStringLiteral("cssTheme")};

QStringList vaults() {
  QStringList folders;
  const QJsonObject all = QJsonDocument::fromJson(read(folder("APPDATA") + QStringLiteral("/obsidian/obsidian.json"))).object().value(QStringLiteral("vaults")).toObject();
  for (const auto& vault : all) {
    const QString settings = QDir::fromNativeSeparators(vault.toObject().value(QStringLiteral("path")).toString()) + QStringLiteral("/.obsidian");
    if (QFileInfo(settings).isAbsolute() && QFileInfo(settings).isDir()) folders << settings;
  }
  return folders;
}

bool applyObsidian(const Theme&, QString& error) {
  const QByteArray css = read(state(QStringLiteral("current/theme/obsidian.css")));
  bool ok = true;
  for (const QString& vault : vaults()) {
    const QString dir = vault + QStringLiteral("/themes/Winakase");
    const QJsonObject manifest{{QStringLiteral("name"), QStringLiteral("Winakase")}, {QStringLiteral("version"), QStringLiteral("1.0.0")}, {QStringLiteral("minAppVersion"), QStringLiteral("0.16.0")},
                               {QStringLiteral("author"), QStringLiteral("Winakase")}};
    if (css.isEmpty() || !write(dir + QStringLiteral("/theme.css"), css) || !write(dir + QStringLiteral("/manifest.json"), QJsonDocument(manifest).toJson())) {
      error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(dir));
      ok = false;
    } else ok &= setValue(QStringLiteral("obsidian"), vault + QStringLiteral("/appearance.json"), kCssTheme, QStringLiteral("\"Winakase\""), error);
  }
  return ok;
}

bool restoreObsidian(QString& error) {
  if (!restoreValues(QStringLiteral("obsidian"), kCssTheme, QStringLiteral("Winakase\""), error)) return false;
  for (const QString& vault : vaults()) removeFolder(vault + QStringLiteral("/themes/Winakase"));
  return true;
}

// ---------------------------------------------------------------- the apps

struct App {
  const char* name;
  bool (*apply)(const Theme&, QString&);
  bool (*restore)(QString&);
};
// ---------------------------------------------------------------- Chrome and Brave

// Their colour is a policy: the script asks an administrator once, so it is off until asked for.
bool applyChrome(const Theme& theme, QString&) {
  QString color = theme.colors.value(QStringLiteral("background"));
  // Chrome makes a theme from the colour, and a trace of yellow in a light one (#fffcf0)
  // comes out as bright yellow. Less of it gives the tint that was meant.
  if (const QColor light(color); theme.light() && light.hslSaturationF() > 0.4f) color = QColor::fromHslF(light.hslHueF(), 0.4f, light.lightnessF()).name();
  if (!testing() && !color.isEmpty()) launchDetached({QStringLiteral("winakase-browser-theme"), QStringLiteral("apply"), color});
  return true;
}

constexpr App kApps[] = {{"windows", applyWindows, restoreWindows}, {"terminal", applyTerminal, restoreTerminal}, {"vscode", applyEditors, restoreEditors}, {"zed", applyZed, restoreZed},
                         {"obsidian", applyObsidian, restoreObsidian}, {"chrome", applyChrome, nullptr}, {"claude", nullptr, nullptr}, {"herdr-app", nullptr, nullptr}, {"pi", nullptr, nullptr}, {"t3code", nullptr, nullptr}};
const App* find(const QString& name) {
  for (const App& app : kApps)
    if (name == QLatin1String(app.name)) return &app;
  return nullptr;
}

} // namespace

QStringList names() {
  QStringList all;
  for (const App& app : kApps) all << QLatin1String(app.name);
  return all;
}

bool included(const QString& app) {
  if (app == QLatin1String("chrome")) return QFileInfo::exists(state(QStringLiteral("toggles/follow-chrome-theme-changes")));
  return !QFileInfo::exists(flag(app));
}

bool apply(const QString& name, QString& error) {
  const App* app = find(name);
  if (!app || !included(name)) return true;
  if (!app->apply) {
    launchDetached({QStringLiteral("omarchy-theme-set-") + name});
    return true;
  }
  const Theme theme = current();
  if (theme.name.isEmpty() || theme.colors.isEmpty()) {
    error = QStringLiteral("no theme is set");
    return false;
  }
  const bool ok = app->apply(theme, error);
  if (ok) qInfo("theme: %s follows %s", qPrintable(name), qPrintable(theme.name));
  return ok;
}

bool terminalFont(const QString& family, QString& error) {
  if (!included(QStringLiteral("terminal"))) return true;
  bool ok = true;
  for (const QString& file : terminalSettings()) ok &= setValue(kFont, file, kFace, json(family), error);
  return ok;
}

bool include(const QString& app, bool on, QString& error) {
  if (app == QLatin1String("chrome")) {
    if (!testing()) launchDetached({QStringLiteral("winakase-browser-theme"), on ? QStringLiteral("setup") : QStringLiteral("remove")});
    return true;
  }
  if (on) {
    QFile::remove(flag(app));
    return apply(app, error);
  }
  const App* known = find(app);
  if (known && known->restore && !known->restore(error)) return false;
  qInfo("theme: %s has its own look again", qPrintable(app));
  return save(app, QJsonValue(QJsonValue::Undefined)) && write(flag(app), {});
}

QStringList restoreAll() {
  QStringList errors;
  for (const App& app : kApps) {
    QString error;
    if (!app.restore) continue;
    if (!app.restore(error)) errors << QStringLiteral("%1: %2").arg(QLatin1String(app.name), error);
    else save(QLatin1String(app.name), QJsonValue(QJsonValue::Undefined));
  }
  if (!testing()) tellWindows(true); // before this process ends
  return errors;
}

} // namespace winakase::qs::themeapps
