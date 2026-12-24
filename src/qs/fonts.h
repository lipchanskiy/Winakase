#pragma once

#include <QString>
#include <QStringList>

namespace winakase::qs::fonts {

// The font Omarchy calls "monospace". It is chosen where omarchy-font-set writes it on
// Linux, .config/fontconfig/fonts.conf; without a choice it is the installed Nerd Font of
// JetBrains Mono, Omarchy's default. The icons in the text are a Nerd Font's, so one
// stands behind any other font.
void useMonospace();
QString monospace(); // empty: none of them is installed
QStringList list();  // the monospaced ones
bool set(const QString& family, QString& error);

} // namespace winakase::qs::fonts
