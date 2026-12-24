#pragma once

// The screens' scale, resolution, rotation and places: what Omarchy's omarchy-hyprland-
// monitor-* commands do in Hyprland, done with Windows' display settings. Windows keeps
// them for each set of monitors by itself.

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QRect>
#include <QSize>
#include <QStringList>

namespace winakase::qs::arrange {

// Rectangles that touch, with other sizes: each stays on the side of its neighbour it was
// on, at the same part of its edge. Hyprland counts in logical pixels and Windows in
// physical ones, so with several scales neither's numbers are the other's.
QList<QRect> carry(const QList<QRect>& from, const QList<QSize>& to);

// The scale Omarchy's panel knows a Windows scale as: 150% is its 1.6.
double panelScale(double scale, int width, int height);

// What a screen ("DISPLAY1") is and can do, in hyprctl's names.
QJsonObject describe(const QString& screen);

// Screens that show another one's picture: {name, description, mirrorOf}.
QList<QJsonObject> mirrors();

// omarchy-hyprland-monitor-{scaling,resolution,rotate,layout,internal-mirror,internal,
// laptop,external-active} and omarchy-hw-external-monitors. False: none of them.
bool run(const QString& name, const QStringList& arguments, int& exitCode, QByteArray& out, QByteArray& err);

} // namespace winakase::qs::arrange
