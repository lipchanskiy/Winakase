#pragma once

// Between the command line (src/cli) and the running shell (src/bridge.cpp), over a named
// pipe of the user's session. Request: a DWORD size, then the command's arguments in
// UTF-8, each ended by a NUL. Answer: a Reply, then its output and its errors.

#include <windows.h>

#include <string>

namespace winakase::bridge {

struct Reply {
  int exitCode;
  DWORD outSize;
  DWORD errSize;
};

constexpr DWORD kMaxRequest = 1024 * 1024;

inline std::wstring pipeName() {
  DWORD session = 0;
  ProcessIdToSessionId(GetCurrentProcessId(), &session);
  // WINAKASE_INSTANCE: a test shell beside the user's (tools/test/headless.sh).
  wchar_t instance[64] = {};
  GetEnvironmentVariableW(L"WINAKASE_INSTANCE", instance, 64);
  return L"\\\\.\\pipe\\Winakase.Shell." + std::to_wstring(session) + instance;
}

} // namespace winakase::bridge
