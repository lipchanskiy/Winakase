#include "gitoffer.h"

#include "git_bash.h"
#include "paths.h"

#include <QFile>

#include <shellapi.h>

#include <thread>

namespace winakase {

void offerGit() {
  if (!git::findBash().empty()) return;
  const QString asked = paths().data + QStringLiteral("/run/git-asked");
  if (QFile::exists(asked)) {
    qInfo("git: not installed (asked before); commands that need bash won't run");
    return;
  }
  if (QFile f(asked); f.open(QIODevice::WriteOnly)) f.write("Winakase asked to install Git for Windows. Delete this file to be asked again.\n");
  qInfo("git: not installed; asking");
  std::thread([] {
    const int answer = MessageBoxW(nullptr,
                                   L"Winakase runs Omarchy's commands in the bash that comes with Git for Windows, and Git isn't installed.\n\n"
                                   L"Install it now? It is installed for you only, with winget.\n\n"
                                   L"Without it the desktop works, but some keys and menu items don't.",
                                   L"Winakase", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
    if (answer != IDYES) return;
    if (git::install(true) && !git::findBash().empty()) return;
    if (MessageBoxW(nullptr, L"Git couldn't be installed. Open its download page?", L"Winakase", MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND) == IDYES)
      ShellExecuteW(nullptr, L"open", git::kDownloadPage, nullptr, nullptr, SW_SHOWNORMAL);
  }).detach();
}

} // namespace winakase
