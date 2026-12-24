#pragma once

// Git for Windows, whose bash runs Omarchy's scripts: finding it and installing it.
// Plain Win32, for the command line and the shell alike.

#include <windows.h>

#include <string>

namespace winakase::git {

inline std::wstring variable(const wchar_t* name) {
  const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
  if (!size) return {};
  std::wstring value(size, L'\0');
  value.resize(GetEnvironmentVariableW(name, value.data(), size));
  return value;
}

// Empty when there is none. Never the bash.exe in System32: that one is WSL.
// WINAKASE_BASH names another one, or one that doesn't exist to try the shell without.
inline std::wstring findBash() {
  const auto there = [](const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; };
  if (const std::wstring chosen = variable(L"WINAKASE_BASH"); !chosen.empty()) return there(chosen) ? chosen : std::wstring();
  for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
    wchar_t path[MAX_PATH] = {};
    DWORD size = sizeof(path);
    if (RegGetValueW(root, L"SOFTWARE\\GitForWindows", L"InstallPath", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, path, &size) != ERROR_SUCCESS) continue;
    if (const std::wstring bash = std::wstring(path) + L"\\bin\\bash.exe"; there(bash)) return bash;
  }
  for (const std::wstring& bash : {variable(L"ProgramFiles") + L"\\Git\\bin\\bash.exe", variable(L"LOCALAPPDATA") + L"\\Programs\\Git\\bin\\bash.exe"})
    if (there(bash)) return bash;
  return {};
}

// winget picks the build for this computer (x64 or ARM64); for this user, so without
// an administrator prompt.
constexpr const wchar_t* kInstall =
    L"winget.exe install --exact --id Git.Git --source winget --scope user --accept-source-agreements --accept-package-agreements";
constexpr const wchar_t* kDownloadPage = L"https://git-scm.com/download/win";

// Runs winget, in a console of its own or this one, and waits. False when there is no
// winget or it failed.
inline bool install(bool ownConsole) {
  std::wstring line = kInstall;
  STARTUPINFOW startup{sizeof(startup)};
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, ownConsole ? CREATE_NEW_CONSOLE : 0, nullptr, nullptr, &startup, &process)) return false;
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return code == 0;
}

} // namespace winakase::git
