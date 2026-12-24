#include "lua.h"

namespace winakase::lua {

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

} // namespace winakase::lua
