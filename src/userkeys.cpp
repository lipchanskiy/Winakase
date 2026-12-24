#include "userkeys.h"

#include "qs/commands.h"
#include "qs/hyprland.h"
#include "qs/ipc.h"
#include "wm/hotkeys.h"

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QVariant>

#include <optional>

namespace winakase {
namespace {

using Action = std::function<void()>;

// The end of the Lua string that starts at `at`, one past its closing quote.
qsizetype endOfString(const QString& s, qsizetype at) {
  const QChar quote = s[at];
  for (qsizetype i = at + 1; i < s.size(); i++) {
    if (s[i] == QLatin1Char('\\')) i++;
    else if (s[i] == quote) return i + 1;
    else if (s[i] == QLatin1Char('\n')) return -1;
  }
  return -1;
}

bool isQuote(QChar c) { return c == QLatin1Char('"') || c == QLatin1Char('\''); }

// Comments become spaces: places and lines stay what they were.
QString withoutComments(QString s) {
  for (qsizetype i = 0; i < s.size(); i++) {
    if (isQuote(s[i])) {
      const qsizetype end = endOfString(s, i);
      if (end < 0) continue;
      i = end - 1;
    } else if (s[i] == QLatin1Char('-') && i + 1 < s.size() && s[i + 1] == QLatin1Char('-')) {
      const bool block = QStringView(s).mid(i + 2).startsWith(QLatin1String("[["));
      qsizetype end = block ? s.indexOf(QLatin1String("]]"), i) : s.indexOf(QLatin1Char('\n'), i);
      end = end < 0 ? s.size() : block ? end + 2 : end;
      for (; i < end; i++)
        if (s[i] != QLatin1Char('\n')) s[i] = QLatin1Char(' ');
      i--;
    }
  }
  return s;
}

// The comma-separated parts from `at` to the bracket that closes them; its place in `end`.
QStringList parts(const QString& s, qsizetype at, qsizetype* end) {
  QStringList out;
  int depth = 0;
  qsizetype from = at;
  *end = -1;
  for (qsizetype i = at; i < s.size(); i++) {
    const QChar c = s[i];
    if (isQuote(c)) {
      i = endOfString(s, i) - 1;
      if (i < 0) return {};
    } else if (QStringLiteral("({[").contains(c)) {
      depth++;
    } else if (QStringLiteral(")}]").contains(c)) {
      if (depth-- > 0) continue;
      if (const QString last = s.mid(from, i - from).trimmed(); !last.isEmpty()) out << last;
      *end = i;
      return out;
    } else if (c == QLatin1Char(',') && !depth) {
      out << s.mid(from, i - from).trimmed();
      from = i + 1;
    }
  }
  return {};
}

std::optional<QString> stringOf(const QString& arg) {
  if (arg.size() < 2 || !isQuote(arg[0]) || endOfString(arg, 0) != arg.size()) return {};
  QString out;
  for (qsizetype i = 1; i < arg.size() - 1; i++) {
    if (arg[i] == QLatin1Char('\\') && i + 2 < arg.size()) {
      i++;
      out += arg[i] == QLatin1Char('n') ? QLatin1Char('\n') : arg[i] == QLatin1Char('t') ? QLatin1Char('\t') : arg[i];
    } else {
      out += arg[i];
    }
  }
  return out;
}

QString quoted(const QString& word) { return QLatin1Char('\'') + QString(word).replace(QLatin1Char('\''), QLatin1String("'\\''")) + QLatin1Char('\''); }

// A command line, in bash as Hyprland's exec has it in a shell. The braces keep a plain
// line from being taken for one of the shell's own commands only.
Action lineAction(const QString& line) {
  const QStringList plain = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
  static const QRegularExpression syntax(QStringLiteral(R"re([|&;<>()$`"'\\*?\[\]{}~#=\n])re"));
  if (!line.contains(syntax) && qs::canRun(plain)) return [plain] { qs::launchDetached(plain); };
  return [line] { qs::launchDetached({QStringLiteral("bash"), QStringLiteral("-c"), QStringLiteral("{ %1\n}").arg(line)}); };
}

Action shellAction(const std::function<QObject*()>& root, const QString& plugin, const QString& payload) {
  return [root, plugin, payload] {
    if (QObject* shell = root()) QMetaObject::invokeMethod(shell, "toggle", Q_ARG(QVariant, plugin), Q_ARG(QVariant, payload));
  };
}

// The third argument of o.bind, as command_from in Omarchy's helpers.lua reads it.
Action actionOf(const QString& arg, const QString& description, const std::function<QObject*()>& root) {
  if (const auto line = stringOf(arg)) return line->trimmed().isEmpty() ? Action{} : lineAction(*line);
  static const QRegularExpression call(QStringLiteral(R"re(^(o\.launch_terminal|o\.launch|o\.launch_webapp|o\.launch_webapp_sole|o\.launch_sole|hl\.dsp\.exec_cmd)\()re"));
  if (const auto m = call.match(arg); m.hasMatch()) {
    qsizetype end = -1;
    QStringList words;
    for (const QString& part : parts(arg, m.capturedEnd(), &end)) {
      const auto word = stringOf(part);
      if (!word) return {};
      words << *word;
    }
    if (end != arg.size() - 1) return {};
    const QString name = m.captured(1);
    if (name == QLatin1String("o.launch_terminal")) return lineAction(QStringLiteral("omarchy-launch-terminal"));
    if (words.isEmpty()) return {};
    if (name == QLatin1String("hl.dsp.exec_cmd")) return lineAction(words[0]);
    if (name == QLatin1String("o.launch")) return lineAction(QStringLiteral("omarchy-launch-app -- ") + words[0]);
    if (name == QLatin1String("o.launch_webapp")) return lineAction(QStringLiteral("omarchy-launch-webapp ") + quoted(words[0]));
    if (words.size() < 2) return {};
    if (name == QLatin1String("o.launch_webapp_sole")) return lineAction(QStringLiteral("omarchy-launch-or-focus-webapp %1 %2").arg(quoted(words[0]), quoted(words[1])));
    return lineAction(QStringLiteral("omarchy-launch-or-focus %1 %2").arg(quoted(words[0]), quoted(QStringLiteral("omarchy-launch-app -- ") + words[1])));
  }
  if (arg.startsWith(QLatin1String("hl.dsp."))) return qs::Hyprland::instance() ? qs::Hyprland::instance()->parseDispatch(arg) : Action{};
  if (!arg.startsWith(QLatin1Char('{'))) return {};

  qsizetype end = -1;
  QHash<QString, QString> t;
  static const QRegularExpression field(QStringLiteral(R"re(^(\w+)\s*=\s*(.+)$)re"), QRegularExpression::DotMatchesEverythingOption);
  for (const QString& part : parts(arg, 1, &end)) {
    const auto m = field.match(part);
    if (!m.hasMatch()) return {};
    t.insert(m.captured(1), stringOf(m.captured(2)).value_or(m.captured(2) == QLatin1String("false") ? QString() : m.captured(2)));
  }
  const auto has = [&t](const char* key) { return !t.value(QLatin1String(key)).isEmpty(); };
  const auto get = [&t](const char* key) { return t.value(QLatin1String(key)); };
  if (has("omarchy")) return lineAction(QStringLiteral("omarchy-launch-") + get("omarchy"));
  if (has("menu"))
    return shellAction(root, QStringLiteral("omarchy.menu"),
                       QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("menu"), get("menu")}}).toJson(QJsonDocument::Compact)));
  if (has("panel")) return shellAction(root, get("panel"), QStringLiteral("{}"));
  if (has("audio")) return lineAction(QStringLiteral("omarchy-audio-output-volume ") + get("audio"));
  if (has("ipc")) {
    const QString target = get("ipc").section(QLatin1Char('.'), 0, -2), function = get("ipc").section(QLatin1Char('.'), -1);
    return [target, function] { qs::IpcHandler::call(target, function); };
  }
  if (has("launch") && has("focus"))
    return lineAction(QStringLiteral("omarchy-launch-or-focus %1 %2").arg(quoted(get("focus")), quoted(QStringLiteral("omarchy-launch-app -- ") + get("launch"))));
  if (has("launch")) return lineAction(QStringLiteral("omarchy-launch-app -- ") + get("launch"));
  if (has("webapp") && has("focus")) return lineAction(QStringLiteral("omarchy-launch-or-focus-webapp %1 %2").arg(quoted(description), quoted(get("webapp"))));
  if (has("webapp")) return lineAction(QStringLiteral("omarchy-launch-webapp ") + quoted(get("webapp")));
  if (has("tui")) return lineAction((has("focus") ? QStringLiteral("omarchy-launch-or-focus-tui ") : QStringLiteral("omarchy-launch-tui ")) + quoted(get("tui")));
  return {};
}

} // namespace

QStringList applyUserKeys(wm::Hotkeys& hotkeys, const QString& path, const std::function<QObject*()>& shellRoot) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
  const QString text = withoutComments(QString::fromUtf8(file.readAll()));
  static const QRegularExpression statement(QStringLiteral(R"re((?<![\w.])(o\.bind_toggle|o\.bind_hold|o\.rebind|o\.bind|hl\.bind|hl\.unbind)\s*\()re"));
  QStringList problems;
  int bound = 0, unbound = 0;
  for (qsizetype at = 0;;) {
    const auto m = statement.match(text, at);
    if (!m.hasMatch()) break;
    const qsizetype line = QStringView(text).left(m.capturedStart()).count(QLatin1Char('\n')) + 1;
    const auto problem = [&](const QString& what) { problems << QStringLiteral("line %1: %2").arg(line).arg(what); };
    qsizetype end = -1;
    const QStringList args = parts(text, m.capturedEnd(), &end);
    at = m.capturedEnd();
    if (end < 0) {
      problem(QStringLiteral("a bracket or a quote isn't closed"));
      continue;
    }
    at = end + 1;
    const QString what = m.captured(1);
    const auto chord = stringOf(args.value(0));
    if (!chord) {
      problem(QStringLiteral("the keys must be written out in quotes"));
      continue;
    }
    if (what == QLatin1String("hl.unbind")) {
      hotkeys.unbind(*chord);
      unbound++;
      continue;
    }
    const bool plain = what == QLatin1String("hl.bind"); // no description
    const QString description = plain ? QString() : stringOf(args.value(1)).value_or(QString());
    const QString value = args.value(plain ? 1 : 2);
    Action action;
    if (what == QLatin1String("o.bind_toggle")) {
      if (const auto name = stringOf(value)) action = lineAction(QStringLiteral("omarchy-toggle-") + *name);
    } else if (what != QLatin1String("o.bind_hold")) {
      action = actionOf(value, description, shellRoot);
    }
    if (!action) {
      problem(QStringLiteral("%1 can't do this on Windows").arg(*chord));
      continue;
    }
    if (what == QLatin1String("o.rebind")) hotkeys.unbind(*chord);
    if (hotkeys.bind(*chord, description.isEmpty() ? value : description, action)) bound++;
    else problem(QStringLiteral("no such key: %1").arg(*chord));
  }
  qInfo("bindings: %d of the user's own keys, %d taken away, %d lines not understood", bound, unbound, int(problems.size()));
  for (const QString& p : std::as_const(problems)) qInfo("bindings: bindings.lua %s", qPrintable(p));
  return problems;
}

} // namespace winakase
