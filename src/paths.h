#pragma once

// Where Winakase finds its files and keeps its state.
//
//  - Installed (MSIX or the release folder): resources in <exe dir>/share/winakase
//    (Omarchy, stubs, branding, Windows scripts), the shell's own state (staged Omarchy,
//    journals, log) in %LOCALAPPDATA%\Winakase, and HOME the user's profile, so the
//    settings live in ~/.config/winakase like Omarchy's do on Linux.
//  - From the source tree (no share/winakase beside the exe): resources in the
//    checkout, everything else sandboxed in <checkout>/.sandbox, HOME included.
//
// WINAKASE_DATA and WINAKASE_HOME override the state folder and HOME (testing an
// installed build without touching the real profile).

#include <QString>

namespace winakase {

struct Paths {
  bool installed = false;
  QString version;
  QString resources; // branding/, windows/, stubs/, plugins/
  QString omarchy;   // the Omarchy tree to stage
  QString data;      // the shell's writable state: stage/, run/, winakase.log, captures/
  QString home;      // HOME for the shell and Omarchy
};

// Call once QCoreApplication exists. `omarchy` overrides the Omarchy tree (--omarchy).
const Paths& initPaths(const QString& omarchy = QString());
const Paths& paths();

} // namespace winakase
