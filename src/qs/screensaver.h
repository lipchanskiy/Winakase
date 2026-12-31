#pragma once

#include <QString>
#include <QStringList>

namespace winakase::qs::screensaver {

// Omarchy's screensaver (omarchy-launch-screensaver): the text in
// ~/.config/omarchy/branding/screensaver.txt, brought in by one effect after another in the
// theme's colours, on every screen, until a key, a click or the mouse moves.
//
// When it comes up, and whether the computer locks with it, is Windows' business: this is one
// of its screensavers (src/scr/main.cpp), off until the user chooses it there.

// Puts Winakase.scr into the data folder, and the texts it can show into the settings.
void prepare(const QString& home, const QString& omarchy, const QString& data);
bool on();       // Windows shows this one when nobody is there
bool toggle();   // false: it wasn't chosen yet, and Windows' settings are open for that
void settings(); // Windows' settings, with this one chosen
void start();    // now, in a process of its own

// That process (--screensaver): ends with the process `parent`. `frame`: the window in Windows'
// settings that shows a small one, or 0.
int show(const QString& home, const QString& omarchy, quint32 parent, quintptr frame);

// Pictures of each effect half way and at its end, for tests.
int savePictures(const QString& text, const QString& dir);

// omarchy-transcode-ascii: an image as text, in Omarchy's two styles.
bool transcode(const QStringList& args, QString& out, QString& error);

} // namespace winakase::qs::screensaver
