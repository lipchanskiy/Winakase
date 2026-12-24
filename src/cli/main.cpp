// winakase: the command line, Omarchy's `omarchy` on Windows.
//
//   winakase theme list        Omarchy's router and commands, in Git's bash, from the
//                              command folder the shell prepares (src/clicommands.cpp)
//   winakase start             start the desktop
//   winakase --quit, --restore, ...   winakase-shell's own switches
//   winakase --run <command...>       one command by its file name, for the shell itself
//   winakase --bash <script> [args...]  a script of the shell's QML, likewise
//   winakase --in-shell <command...>  ask the running shell (hyprctl, omarchy-shell)
//
// Plain Win32: it starts for every command, so it loads nothing it can do without.

#include "../bridge_protocol.h"
#include "../git_bash.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

using Strings = std::vector<std::wstring>;

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring env(const wchar_t* name) {
  const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
  if (!size) return {};
  std::wstring value(size, L'\0');
  value.resize(GetEnvironmentVariableW(name, value.data(), size));
  return value;
}

std::wstring exeDir() {
  std::wstring path(32768, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
  return path.substr(0, path.find_last_of(L'\\'));
}

// C:\Users\me -> /c/Users/me, as Git's bash names it.
std::wstring unixPath(std::wstring path) {
  for (auto& c : path) if (c == L'\\') c = L'/';
  if (path.size() > 1 && path[1] == L':') path = std::wstring(L"/") + wchar_t(towlower(path[0])) + path.substr(2);
  return path;
}

// Quoting as CommandLineToArgvW and the CRT read it back.
void appendArgument(std::wstring& line, const std::wstring& arg) {
  if (!line.empty()) line += L' ';
  if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    line += arg;
    return;
  }
  line += L'"';
  size_t slashes = 0;
  for (const wchar_t c : arg) {
    if (c == L'\\') { slashes++; continue; }
    line.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
    slashes = 0;
    line += c;
  }
  line.append(slashes * 2, L'\\');
  line += L'"';
}

// With `together`, ending this process ends the child too: the shell stops a command by
// stopping what it started. What a script leaves running when it ends by itself stays.
int run(const Strings& command, bool wait = true, bool together = false) {
  std::wstring line;
  for (const auto& arg : command) appendArgument(line, arg);
  STARTUPINFOW startup{sizeof(startup)};
  PROCESS_INFORMATION process{};
  // Ctrl+C is the child's to handle; this process waits for what it makes of it.
  if (wait) SetConsoleCtrlHandler([](DWORD event) -> BOOL { return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT; }, TRUE);
  if (!CreateProcessW(command[0].c_str(), line.data(), nullptr, nullptr, wait, (wait ? 0 : DETACHED_PROCESS) | (together ? CREATE_SUSPENDED : 0), nullptr, nullptr, &startup, &process)) {
    std::fwprintf(stderr, L"winakase: cannot start %ls (error %lu)\n", command[0].c_str(), GetLastError());
    return 126;
  }
  DWORD code = 0;
  HANDLE job = nullptr;
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  if (together) {
    job = CreateJobObjectW(nullptr, nullptr);
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
  }
  if (wait) {
    WaitForSingleObject(process.hProcess, INFINITE);
    if (job) {
      limits.BasicLimitInformation.LimitFlags = 0;
      SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }
    GetExitCodeProcess(process.hProcess, &code);
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return int(code);
}

std::string utf8(const std::wstring& text) {
  std::string out(size_t(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()), nullptr, nullptr);
  return out;
}

bool readAll(HANDLE pipe, void* data, DWORD size) {
  auto* at = static_cast<char*>(data);
  while (size) {
    DWORD got = 0;
    if (!ReadFile(pipe, at, size, &got, nullptr) || !got) return false;
    at += got;
    size -= got;
  }
  return true;
}

bool copyOut(HANDLE pipe, DWORD size, DWORD stream) {
  char buffer[4096];
  while (size) {
    const DWORD chunk = size < sizeof(buffer) ? size : DWORD(sizeof(buffer));
    if (!readAll(pipe, buffer, chunk)) return false;
    DWORD written = 0;
    WriteFile(GetStdHandle(stream), buffer, chunk, &written, nullptr);
    size -= chunk;
  }
  return true;
}

int inShell(const Strings& command) {
  const std::wstring name = winakase::bridge::pipeName();
  HANDLE pipe = INVALID_HANDLE_VALUE;
  for (int attempt = 0; attempt < 3; attempt++) {
    pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(name.c_str(), 2000)) break;
  }
  if (pipe == INVALID_HANDLE_VALUE) {
    std::fputs("Winakase is not running. Start it with: winakase start\n", stderr);
    return 1;
  }
  std::string request;
  for (const auto& arg : command) request += utf8(arg) + '\0';
  const DWORD size = DWORD(request.size());
  DWORD written = 0;
  winakase::bridge::Reply reply{};
  if (!WriteFile(pipe, &size, sizeof(size), &written, nullptr) || !WriteFile(pipe, request.data(), size, &written, nullptr) ||
      !readAll(pipe, &reply, sizeof(reply)) || !copyOut(pipe, reply.outSize, STD_OUTPUT_HANDLE) || !copyOut(pipe, reply.errSize, STD_ERROR_HANDLE)) {
    std::fputs("winakase: the shell did not answer\n", stderr);
    return 1;
  }
  return reply.exitCode;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
  Strings args(argv + 1, argv + argc);
  const std::wstring dir = exeDir(), shell = dir + L"\\winakase-shell.exe";
  const std::wstring first = args.empty() ? L"" : args[0];

  if (first == L"--in-shell") return args.size() > 1 ? inShell(Strings(args.begin() + 1, args.end())) : 2;
  if (first == L"start" && args.size() == 1) return run({shell}, false);
  if (first == L"quit" && args.size() == 1) return run({shell, L"--quit"});
  if (first == L"--quit" || first == L"--restore") {
    args.insert(args.begin(), shell);
    return run(args);
  }

  // The same folders as src/paths.cpp.
  const bool installed = exists(dir + L"\\share\\winakase\\stubs");
  std::wstring data = env(L"WINAKASE_DATA"), home = env(L"WINAKASE_HOME");
  const std::wstring resources = installed ? dir + L"\\share\\winakase" : std::wstring(TEXT(WINAKASE_SOURCE_DIR));
  if (data.empty()) data = installed ? env(L"LOCALAPPDATA") + L"\\Winakase" : resources + L"\\.sandbox";
  if (home.empty()) home = installed ? env(L"USERPROFILE") : data + L"\\home";
  const std::wstring commands = data + L"\\stage\\bin";
  if (!exists(commands + L"\\omarchy")) {
    // The folder is made by the shell's build on its first start; this makes only that.
    if (const int code = run({shell, L"--prepare-commands"}); code || !exists(commands + L"\\omarchy")) {
      std::fputs("winakase: cannot prepare the commands\n", stderr);
      return code ? code : 1;
    }
  }
  std::wstring bash = winakase::git::findBash();
  if (bash.empty()) {
    std::fputs("winakase runs Omarchy's commands in the bash of Git for Windows, which isn't installed.\n", stderr);
    DWORD mode = 0;
    // Asks in a terminal only: a script can't answer.
    if (first != L"--run" && first != L"--bash" && GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) && GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode)) {
      std::fputs("Install it now, for you only? [y/N] ", stderr);
      const wint_t answer = std::getwchar();
      if ((answer == L'y' || answer == L'Y') && winakase::git::install(false)) bash = winakase::git::findBash();
    }
    if (bash.empty()) {
      std::fputs("To install it: winget install --id Git.Git\n", stderr);
      return 127;
    }
  }
  wchar_t pwsh[MAX_PATH] = {};
  if (!SearchPathW(nullptr, L"pwsh.exe", nullptr, MAX_PATH, pwsh, nullptr)) SearchPathW(nullptr, L"powershell.exe", nullptr, MAX_PATH, pwsh, nullptr);

  // From the shell it is set already, and HOME is the shell's.
  if (first != L"--run" && first != L"--bash") SetEnvironmentVariableW(L"WINAKASE_USER_HOME", env(L"HOME").empty() ? nullptr : env(L"HOME").c_str());
  SetEnvironmentVariableW(L"HOME", unixPath(home).c_str());
  // The shell's copy, with Winakase's menu and branding; the original before its first start.
  std::wstring omarchy = data + L"\\stage\\omarchy";
  if (!exists(omarchy + L"\\themes")) omarchy = installed ? resources + L"\\omarchy" : resources + L"\\vendor\\omarchy";
  SetEnvironmentVariableW(L"OMARCHY_PATH", unixPath(omarchy).c_str());
  // Only the prepared folder: /usr/bin is Git's here, not Omarchy's packages.
  SetEnvironmentVariableW(L"OMARCHY_SYSTEM_BIN_DIR", L"/nonexistent");
  SetEnvironmentVariableW(L"WINAKASE_CLI", unixPath(dir + L"\\winakase.exe").c_str());
  SetEnvironmentVariableW(L"WINAKASE_PWSH", unixPath(pwsh).c_str());
  SetEnvironmentVariableW(L"WINAKASE_SCRIPTS", unixPath(resources + L"\\windows\\bin").c_str());
  // jq and gum, which Windows lacks (tools/fetch-tools.ps1).
#if defined(_M_ARM64)
  const std::wstring tools = installed ? dir + L"\\tools" : resources + L"\\build-tools\\arm64";
#else
  const std::wstring tools = installed ? dir + L"\\tools" : resources + L"\\build-tools\\x64";
#endif
  SetEnvironmentVariableW(L"WINAKASE_TOOLS", unixPath(tools).c_str());
  SetEnvironmentVariableW(L"PATH", (commands + L";" + tools + L";" + env(L"PATH")).c_str());

  Strings command{bash, L"--noprofile", L"--norc"};
  const bool forShell = first == L"--run" || first == L"--bash";
  if (first == L"--run") {
    if (args.size() < 2 || args[1].find_first_of(L"\\/:") != std::wstring::npos) return 2;
    command.push_back(unixPath(commands + L"\\" + args[1]));
    command.insert(command.end(), args.begin() + 2, args.end());
  } else if (first == L"--bash") {
    if (args.size() < 2) return 2;
    command.push_back(L"-c");
    command.insert(command.end(), args.begin() + 1, args.end());
  } else {
    command.push_back(unixPath(commands + L"\\omarchy"));
    command.insert(command.end(), args.begin(), args.end());
  }
  return run(command, true, forShell);
}
