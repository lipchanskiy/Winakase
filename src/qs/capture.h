#pragma once

// Omarchy's screen captures, which on Linux are other programs' work (omasnap, hyprpicker,
// slurp, tesseract): a screenshot, the text in a part of the screen, a colour. The screen
// is frozen the moment they start; a picture of it on each monitor is what one picks from.

#include <QString>
#include <QStringList>

namespace winakase::qs::capture {

// omarchy-capture-screenshot [region|windows|fullscreen] [copy|save], -text, -color. Starts
// it and returns; started again while one is on screen, it only puts that one away.
// omarchy-capture-screenrecording [--with-desktop-audio] [--with-microphone-audio]
// [--fullscreen] records an MP4 till it is run again; --status and --stop-recording end
// with 1 when nothing is being recorded.
// False when the command isn't one of them.
bool run(const QStringList& command, int& exitCode, QString& error);

} // namespace winakase::qs::capture
