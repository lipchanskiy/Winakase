#pragma once

// Windows' input languages as Hyprland's keyboard layouts: one keyboard that has them all.

#include <QByteArray>
#include <QString>

namespace winakase::qs::keyboard {

// The keyboards of `hyprctl devices -j`, as a JSON array.
QByteArray devicesJson();
// `xkbcli list`: the layouts' language codes, which Omarchy's bar shows.
QByteArray xkbList();
// hyprctl switchxkblayout <keyboard> next|prev|<index>: for the window being typed in.
bool switchTo(const QString& which);
// The layout being typed with, for the activelayout event: "<keyboard>,<layout>".
// Empty while it is the same as at the last call.
QString changed();

} // namespace winakase::qs::keyboard
