#pragma once

#include <QSize>
#include <QString>

namespace winakase {

struct StagePaths {
  QString sandbox;     // the shell's state folder (paths().data)
  QString omarchy;     // staged copy of the Omarchy checkout (OMARCHY_PATH)
  QString shell;       // <omarchy>/shell
  QString imports;     // import path that holds the `qs` junction
  QString home;        // sandboxed HOME
};

// Copies the Omarchy checkout into the sandbox, synthesizes the qmldir files Quickshell
// would generate in memory, links `qs` to the shell root and seeds a sandboxed HOME.
// An installed build restages by itself when its version or Omarchy's changes.
// A theme's own wallpaper, our mark in its colours; and a picture cut to a size, as JPEG.
bool linkWallpaper(const QString& link, const QString& target); // current/background
bool drawBackground(const QString& themeDir, const QString& target);
bool drawThumbnail(const QString& image, const QString& target, const QSize& size);

bool prepareStage(const QString& omarchySource, bool restage, StagePaths& out);

} // namespace winakase
