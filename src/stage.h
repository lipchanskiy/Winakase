#pragma once

#include <QString>

namespace winakase {

struct StagePaths {
  QString sandbox;     // <project>/.sandbox
  QString omarchy;     // staged copy of the Omarchy checkout (OMARCHY_PATH)
  QString shell;       // <omarchy>/shell
  QString imports;     // import path that holds the `qs` junction
  QString home;        // sandboxed HOME
};

// Copies the Omarchy checkout into the sandbox, synthesizes the qmldir files Quickshell
// would generate in memory, links `qs` to the shell root and seeds a sandboxed HOME.
bool prepareStage(const QString& omarchySource, bool restage, StagePaths& out);

} // namespace winakase
