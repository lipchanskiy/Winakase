#pragma once

// The screens for Omarchy's display panel: their brightness (the built-in panel through
// WMI, others over DDC/CI) and the night light. A monitor takes its time to answer, so it
// is asked on a thread of its own, and what it said last is what the panel gets.

#include <QByteArray>
#include <QString>

namespace winakase::qs::display {

void start();
void stop();

// 1..100; -1 when the screen has no brightness to set. By ShellScreen's name.
int brightness(const QString& screen);
bool setBrightness(const QString& screen, int percent);
void readAgain(); // for the next question

// omarchy-monitor-state's nine lines.
QByteArray state();

// Kelvin; 6500 leaves the colours alone.
int temperature();
bool setTemperature(int kelvin);

} // namespace winakase::qs::display
