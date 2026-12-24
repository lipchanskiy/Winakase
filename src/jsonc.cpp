#include "jsonc.h"

#include <QJsonDocument>
#include <QJsonArray>

namespace winakase::jsonc {
namespace {

struct Member {
  qsizetype keyStart = -1, valueStart = -1, valueEnd = -1;
};

struct Object {
  qsizetype open = -1, close = -1; // its braces
  QList<Member> members;
  qsizetype find = -1;             // the member asked for
};

class Reader {
public:
  explicit Reader(const QString& text) : s(text) {}

  bool space() { // and comments
    while (i < s.size()) {
      if (s[i].isSpace() || s[i] == QChar(0xfeff)) i++;
      else if (s[i] == QLatin1Char('/') && i + 1 < s.size() && s[i + 1] == QLatin1Char('/')) {
        while (i < s.size() && s[i] != QLatin1Char('\n')) i++;
      } else if (s[i] == QLatin1Char('/') && i + 1 < s.size() && s[i + 1] == QLatin1Char('*')) {
        const qsizetype end = s.indexOf(QLatin1String("*/"), i + 2);
        if (end < 0) return false;
        i = end + 2;
      } else break;
    }
    return true;
  }

  bool string(QString* value = nullptr) {
    const qsizetype start = i;
    if (i >= s.size() || s[i] != QLatin1Char('"')) return false;
    for (i++; i < s.size(); i++) {
      if (s[i] == QLatin1Char('\\')) i++;
      else if (s[i] == QLatin1Char('\n')) return false;
      else if (s[i] == QLatin1Char('"')) {
        i++;
        if (value) *value = QJsonDocument::fromJson("[" + s.mid(start, i - start).toUtf8() + "]").array().at(0).toString();
        return true;
      }
    }
    return false;
  }

  bool object(const QString& key, Object& out, int depth) {
    if (depth > 200 || i >= s.size() || s[i] != QLatin1Char('{')) return false;
    out = {};
    out.open = i++;
    for (;;) {
      if (!space() || i >= s.size()) return false;
      if (s[i] == QLatin1Char('}')) {
        out.close = i++;
        return true;
      }
      Member m;
      QString name;
      m.keyStart = i;
      if (!string(&name) || !space() || i >= s.size() || s[i++] != QLatin1Char(':') || !space()) return false;
      m.valueStart = i;
      if (!value(depth + 1)) return false;
      m.valueEnd = i;
      if (name == key) out.find = out.members.size(); // the last one counts, as for their readers
      out.members << m;
      if (!space() || i >= s.size()) return false;
      if (s[i] == QLatin1Char(',')) i++;
      else if (s[i] != QLatin1Char('}')) return false;
    }
  }

  bool value(int depth) {
    if (depth > 200 || i >= s.size()) return false;
    if (s[i] == QLatin1Char('"')) return string();
    if (s[i] == QLatin1Char('{')) {
      Object skipped;
      return object({}, skipped, depth);
    }
    if (s[i] == QLatin1Char('[')) {
      i++;
      for (;;) {
        if (!space() || i >= s.size()) return false;
        if (s[i] == QLatin1Char(']')) {
          i++;
          return true;
        }
        if (!value(depth + 1) || !space() || i >= s.size()) return false;
        if (s[i] == QLatin1Char(',')) i++;
        else if (s[i] != QLatin1Char(']')) return false;
      }
    }
    const qsizetype start = i;
    while (i < s.size() && (s[i].isLetterOrNumber() || QStringLiteral("+-.").contains(s[i]))) i++;
    return i > start;
  }

  const QString& s;
  qsizetype i = 0;
};

// The object holding the path's last key that is there; `depth` is how many keys led to it.
bool locate(const QString& text, const QStringList& path, Object& object, qsizetype& depth) {
  {
    Reader whole(text);
    Object root;
    if (path.isEmpty() || !whole.space() || !whole.object({}, root, 0) || !whole.space() || whole.i != text.size()) return false;
  }
  Reader r(text);
  r.space();
  for (depth = 0;; depth++) {
    if (!r.object(path[depth], object, 0)) return false;
    if (object.find < 0 || depth == path.size() - 1) return true;
    r.i = object.members[object.find].valueStart;
    if (text[r.i] != QLatin1Char('{')) return false;
  }
}

QString quoted(const QString& s) {
  const QByteArray json = QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact);
  return QString::fromUtf8(json.mid(1, json.size() - 2));
}

} // namespace

bool get(const QString& text, const QStringList& path, QString& value) {
  Object object;
  qsizetype depth = 0;
  value.clear();
  if (!locate(text, path, object, depth)) return false;
  if (depth == path.size() - 1 && object.find >= 0) {
    const Member& m = object.members[object.find];
    value = text.mid(m.valueStart, m.valueEnd - m.valueStart);
  }
  return true;
}

bool set(QString& text, const QStringList& path, const QString& value) {
  Object object;
  qsizetype depth = 0;
  if (!locate(text, path, object, depth)) return false;
  if (object.find >= 0) {
    const Member& m = object.members[object.find];
    text.replace(m.valueStart, m.valueEnd - m.valueStart, value);
    return true;
  }
  QString added = value;
  for (qsizetype i = path.size() - 1; i > depth; i--) added = QStringLiteral("{ %1: %2 }").arg(quoted(path[i]), added);
  added = quoted(path[depth]) + QStringLiteral(": ") + added;
  if (object.members.isEmpty()) {
    text.insert(object.open + 1, QLatin1Char(' ') + added + QLatin1Char(' '));
    return true;
  }
  // Before the first member, with its line and indent.
  const qsizetype first = object.members.first().keyStart;
  qsizetype blank = first;
  while (blank > object.open + 1 && text[blank - 1].isSpace()) blank--;
  text.insert(first, added + QLatin1Char(',') + (blank < first ? text.mid(blank, first - blank) : QStringLiteral(" ")));
  return true;
}

bool remove(QString& text, const QStringList& path) {
  Object object;
  qsizetype depth = 0;
  if (!locate(text, path, object, depth)) return false;
  if (object.find < 0 || depth != path.size() - 1) return true;
  const Member& m = object.members[object.find];
  Reader r(text);
  r.i = m.valueEnd;
  r.space();
  qsizetype from = m.keyStart, to = m.valueEnd;
  if (r.i < text.size() && text[r.i] == QLatin1Char(',')) {
    to = r.i + 1;
    while (to < text.size() && text[to].isSpace()) to++; // up to the next one, in its place
    if (to < text.size() && text[to] == QLatin1Char('}')) to = r.i + 1;
  }
  text.remove(from, to - from);
  return true;
}

} // namespace winakase::jsonc
