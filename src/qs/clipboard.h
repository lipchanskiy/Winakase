#pragma once

// What Omarchy's clipboard history watches the clipboard with (wl-paste --watch and its
// capture.sh), here by Windows' own notice of a change. Copies marked as secret, as password
// managers do, aren't recorded, and nothing is where a policy turns the history off.

#include <QByteArray>
#include <QString>

#include <functional>

class QObject;

namespace winakase::qs::clipboard {

// Calls `line` with capture.sh's JSON for each copy of the kind ("text" or "image/png")
// while `owner` lives.
void watch(QObject* owner, const QString& kind, std::function<void(const QByteArray& line)> line);
// The same for the text that is on it now, before returning.
void current(QObject* owner, std::function<void(const QByteArray& line)> line);

} // namespace winakase::qs::clipboard
