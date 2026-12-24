#pragma once

// Just enough of Lua's text to read the statements in Omarchy's config files: they are
// read, not run.

#include <QString>
#include <QStringList>

#include <optional>

namespace winakase::lua {

bool isQuote(QChar c);
// The end of the string that starts at `at`, one past its closing quote; -1 without one.
qsizetype endOfString(const QString& s, qsizetype at);
// Comments become spaces: places and lines stay what they were.
QString withoutComments(QString s);
// The comma-separated parts from `at` to the bracket that closes them; its place in `end`.
QStringList parts(const QString& s, qsizetype at, qsizetype* end);
std::optional<QString> stringOf(const QString& literal);

} // namespace winakase::lua
