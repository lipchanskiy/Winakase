#pragma once

#include <QString>
#include <QStringList>

namespace winakase::jsonc {

// Settings files people write by hand (JSON with comments and trailing commas), changed in
// one place, the rest left letter for letter. Values are JSON text. All return false, with
// the text as it was, when it isn't such a file or something on the path isn't an object.
bool get(const QString& text, const QStringList& path, QString& value); // empty: not there
bool set(QString& text, const QStringList& path, const QString& value);
bool remove(QString& text, const QStringList& path);

} // namespace winakase::jsonc
