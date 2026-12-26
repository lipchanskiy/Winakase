#pragma once

#include <QString>
#include <QStringList>

namespace winakase::qs::screensaver {

// Omarchy's screensaver (omarchy-launch-screensaver): the text in
// ~/.config/omarchy/branding/screensaver.txt, brought in by one effect after another in the
// theme's colours, on every screen, until a key, a click or the mouse moves.

// Starts it after idle.screensaver seconds without input (shell.json, 150), as Omarchy's
// idle service does. Locking is left to Windows.
void follow(const QString& home, const QString& omarchy);
// `force`: also while it is switched off. False when it isn't started.
bool start(bool force);
void stop();
bool running();

// Pictures of each effect half way and at its end, for tests.
int savePictures(const QString& text, const QString& dir);

// omarchy-transcode-ascii: an image as text, in Omarchy's two styles.
bool transcode(const QStringList& args, QString& out, QString& error);

} // namespace winakase::qs::screensaver
