#pragma once

// Dictation through the app the user has for it: Wispr Flow, Superwhisper, Handy and others
// (README lists them), or Windows' own voice typing. Omarchy's omarchy-dictation picks between its own three the same way.

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace winakase::qs::dictation {

bool installed(const QString& app); // "wispr-flow", "handy", "windows"

// The one chosen in Setup > Defaults > Dictation if it is here, else the first that is.
// Empty when there is none and Windows' own wasn't chosen.
QString current();

// Whether the app has the microphone open.
bool recording(const QString& app);

// omarchy-dictation start|stop|toggle, and omarchy-voice: the agent's console with
// dictation into it. False: neither of them.
bool run(const QString& name, const QStringList& arguments, int& exitCode, QByteArray& out, QByteArray& err);

} // namespace winakase::qs::dictation
