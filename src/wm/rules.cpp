#include "rules.h"

#include "../lua.h"

#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace winakase::wm {
namespace {

using Fields = QHash<QString, QString>;

// { a = 1, b = "x" } as its fields, their values as written.
std::optional<Fields> fieldsOf(const QString& table) {
  if (!table.startsWith(QLatin1Char('{'))) return {};
  qsizetype end = -1;
  Fields fields;
  static const QRegularExpression field(QStringLiteral(R"re(^(\w+)\s*=\s*(.+)$)re"), QRegularExpression::DotMatchesEverythingOption);
  for (const QString& part : lua::parts(table, 1, &end)) {
    const auto m = field.match(part);
    if (!m.hasMatch()) return {};
    fields.insert(m.captured(1), m.captured(2).trimmed());
  }
  return end == table.size() - 1 ? std::optional(fields) : std::nullopt;
}

QString plain(const QString& value) { return lua::stringOf(value).value_or(value); }

QStringList pairOf(const QString& value) {
  if (!value.startsWith(QLatin1Char('{'))) return plain(value).split(QLatin1Char(' '), Qt::SkipEmptyParts);
  qsizetype end = -1;
  QStringList two;
  for (const QString& part : lua::parts(value, 1, &end)) two << plain(part);
  return two;
}

const QStringList& known() {
  static const QStringList names{QStringLiteral("float"),      QStringLiteral("tile"),   QStringLiteral("fullscreen"),  QStringLiteral("maximize"),
                                 QStringLiteral("center"),     QStringLiteral("pin"),    QStringLiteral("border_size"), QStringLiteral("no_follow_mouse"),
                                 QStringLiteral("size"),       QStringLiteral("move"),   QStringLiteral("workspace"),   QStringLiteral("idle_inhibit"),
                                 QStringLiteral("tag"),        QStringLiteral("opacity")};
  return names;
}

// a + b * (c - d) with the four names replaced: numbers, + - * / and brackets.
struct Sum {
  QStringView s;
  qsizetype at = 0;
  bool ok = true;
  void space() {
    while (at < s.size() && s[at].isSpace()) at++;
  }
  bool take(char c) {
    space();
    if (at >= s.size() || s[at] != QLatin1Char(c)) return false;
    at++;
    return true;
  }
  double atom() {
    if (take('-')) return -atom();
    if (take('(')) {
      const double v = sum();
      ok &= take(')');
      return v;
    }
    space();
    const qsizetype from = at;
    while (at < s.size() && (s[at].isDigit() || s[at] == QLatin1Char('.'))) at++;
    bool number = false;
    const double v = s.mid(from, at - from).toDouble(&number);
    ok &= number;
    return v;
  }
  double product() {
    double v = atom();
    while (ok) {
      if (take('*')) v *= atom();
      else if (take('/')) {
        const double by = atom();
        ok &= by != 0;
        if (ok) v /= by;
      } else break;
    }
    return v;
  }
  double sum() {
    double v = product();
    while (ok) {
      if (take('+')) v += product();
      else if (take('-')) v -= product();
      else break;
    }
    return v;
  }
};

} // namespace

std::optional<int> Rules::measure(const QString& text, int whole, QSize monitor, QSize window) {
  QString s = text.trimmed();
  if (s.endsWith(QLatin1Char('%'))) {
    bool number = false;
    const double part = s.chopped(1).toDouble(&number);
    return number ? std::optional(qRound(whole * part / 100)) : std::nullopt;
  }
  s.replace(QLatin1String("monitor_w"), QString::number(monitor.width())).replace(QLatin1String("monitor_h"), QString::number(monitor.height()));
  s.replace(QLatin1String("window_w"), QString::number(window.width())).replace(QLatin1String("window_h"), QString::number(window.height()));
  Sum sum{s};
  const double v = sum.sum();
  sum.space();
  return sum.ok && sum.at == s.size() ? std::optional(qRound(v)) : std::nullopt;
}

QStringList Rules::load(const QStringList& files) {
  mRules.clear();
  mLook = {};
  QStringList problems;
  for (const QString& path : files) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
    const QString text = lua::withoutComments(QString::fromUtf8(file.readAll()));
    const auto problem = [&](qsizetype at, const QString& what) {
      problems << QStringLiteral("%1, line %2: %3").arg(QFileInfo(path).fileName()).arg(QStringView(text).left(at).count(QLatin1Char('\n')) + 1).arg(what);
    };
    static const QRegularExpression statement(QStringLiteral(R"re((?<![\w.])o\.window\s*\()re"));
    for (auto it = statement.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      qsizetype end = -1;
      const QStringList arguments = lua::parts(text, m.capturedEnd(), &end);
      const auto effects = fieldsOf(arguments.value(1));
      Fields match;
      if (const auto cls = lua::stringOf(arguments.value(0))) match.insert(QStringLiteral("class"), arguments[0]);
      else if (const auto fields = fieldsOf(arguments.value(0))) match = *fields;
      if (end < 0 || arguments.size() != 2 || !effects || match.isEmpty()) {
        problem(m.capturedStart(), QStringLiteral("not a rule Winakase can read"));
        continue;
      }
      Rule rule;
      bool usable = true;
      for (auto f = match.cbegin(); f != match.cend(); ++f) {
        const QString value = plain(*f);
        if (f.key() == QLatin1String("tag")) {
          rule.tag = value;
          continue;
        }
        const bool whole = f.key() != QLatin1String("path");
        const QRegularExpression pattern(whole ? QRegularExpression::anchoredPattern(value) : value, QRegularExpression::CaseInsensitiveOption);
        if (!pattern.isValid()) {
          problem(m.capturedStart(), pattern.errorString());
          usable = false;
        } else if (f.key() == QLatin1String("class") || f.key() == QLatin1String("initial_class")) rule.cls = pattern;
        else if (f.key() == QLatin1String("title") || f.key() == QLatin1String("initial_title")) rule.title = pattern;
        else if (f.key() == QLatin1String("path")) rule.path = pattern;
        else {
          problem(m.capturedStart(), QStringLiteral("Windows has no \"%1\" to match").arg(f.key()));
          usable = false;
        }
      }
      for (auto f = effects->cbegin(); f != effects->cend(); ++f) {
        if (known().contains(f.key())) rule.effects.insert(f.key(), *f);
        else problem(m.capturedStart(), QStringLiteral("\"%1\" does nothing here").arg(f.key()));
      }
      if (usable && !rule.effects.isEmpty()) mRules << rule;
    }
    const auto number = [&](const char* name, int& to) {
      const QRegularExpression setting(QStringLiteral(R"re((?<![\w.])%1\s*=\s*(\d+))re").arg(QLatin1String(name)));
      // In hl.config only: rules have a border_size too.
      static const QRegularExpression config(QStringLiteral(R"re((?<![\w.])hl\.config\s*\()re"));
      for (auto it = config.globalMatch(text); it.hasNext();) {
        qsizetype end = -1;
        const qsizetype from = it.next().capturedEnd();
        lua::parts(text, from, &end);
        if (end < 0) continue;
        if (const auto m = setting.match(text.mid(from, end - from)); m.hasMatch()) to = qBound(0, m.captured(1).toInt(), 100);
      }
    };
    static const QRegularExpression still(QStringLiteral(R"re(\banimations\s*=\s*\{[^}]*\benabled\s*=\s*(true|false))re"));
    if (const auto m = still.match(text); m.hasMatch()) mLook.animations = m.captured(1) == QLatin1String("true");
    number("gaps_in", mLook.gapsIn);
    number("gaps_out", mLook.gapsOut);
    number("border_size", mLook.border);
  }
  return problems;
}

Ruled Rules::match(const QStringList& classes, const QString& title, const QString& path) const {
  Ruled r;
  for (const Rule& rule : mRules) {
    if (rule.cls && std::none_of(classes.cbegin(), classes.cend(), [&](const QString& c) { return rule.cls->match(c).hasMatch(); })) continue;
    if (rule.title && !rule.title->match(title).hasMatch()) continue;
    if (rule.path && !rule.path->match(path).hasMatch()) continue;
    if (!rule.tag.isEmpty() && !r.tags.contains(rule.tag)) continue;
    for (auto f = rule.effects.cbegin(); f != rule.effects.cend(); ++f) {
      const QString value = plain(*f);
      const bool on = value != QLatin1String("false") && value != QLatin1String("0");
      if (f.key() == QLatin1String("tag")) {
        const QString name = value.startsWith(QLatin1Char('+')) || value.startsWith(QLatin1Char('-')) ? value.mid(1) : value;
        r.tags.removeAll(name);
        if (!value.startsWith(QLatin1Char('-'))) r.tags << name;
      } else if (f.key() == QLatin1String("float")) r.floating = on;
      else if (f.key() == QLatin1String("tile")) r.floating = !on;
      else if (f.key() == QLatin1String("fullscreen")) r.fullscreen = on;
      else if (f.key() == QLatin1String("maximize")) r.maximize = on;
      else if (f.key() == QLatin1String("center")) r.center = on;
      else if (f.key() == QLatin1String("pin")) r.pin = on;
      else if (f.key() == QLatin1String("border_size")) r.noBorder = !on;
      else if (f.key() == QLatin1String("no_follow_mouse")) r.noFollowMouse = on;
      else if (f.key() == QLatin1String("idle_inhibit")) r.idle = value == QLatin1String("none") ? QString() : value;
      else if (f.key() == QLatin1String("opacity")) {
        // Hyprland's "override" sets it instead of multiplying; here there is one opacity.
        QList<double> shares;
        for (const QString& word : value.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
          bool ok = false;
          if (const double share = word.toDouble(&ok); ok) shares << qBound(0.1, share, 1.0);
        }
        if (!shares.isEmpty()) {
          r.opacity = shares.first();
          r.opacityInactive = shares.value(1, shares.first());
        }
      } else if (f.key() == QLatin1String("size") && pairOf(*f).size() == 2) r.size = pairOf(*f);
      else if (f.key() == QLatin1String("move") && pairOf(*f).size() == 2) r.move = pairOf(*f);
      else if (f.key() == QLatin1String("workspace")) {
        r.workspace = value.section(QLatin1Char(' '), 0, 0);
        r.silent = value.endsWith(QLatin1String(" silent"));
      }
    }
  }
  return r;
}

} // namespace winakase::wm
