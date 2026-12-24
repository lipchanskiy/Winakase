// Linux programs that plugins and scripts call and Git's bash lacks, as much of each as they
// use: pgrep, pkill, ping, secret-tool, pw-play. windows/tools-bin leads here.

#include "own.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>

#include <iphlpapi.h>
#include <icmpapi.h>
#include <mmsystem.h>
#include <tlhelp32.h>
#include <wincred.h>
#include <winternl.h>

#include <algorithm>
#include <cstdio>
#include <regex>
#include <set>

namespace winakase::own {

namespace {

std::wstring commandLine(DWORD pid) {
  using Query = NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
  static const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
  const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  std::vector<BYTE> buffer(70000);
  ULONG got = 0;
  std::wstring line;
  if (query && query(process, 60 /* ProcessCommandLineInformation */, buffer.data(), ULONG(buffer.size()), &got) >= 0) {
    const auto* text = reinterpret_cast<const UNICODE_STRING*>(buffer.data());
    line.assign(text->Buffer, text->Length / sizeof(wchar_t));
  }
  CloseHandle(process);
  return line;
}

// pgrep and pkill: [-f] [-x] [-l|-a] [-c] [-n|-o] [-i] [-<signal>] <pattern>. Of this session.
int processes(const Strings& args, bool end) {
  bool full = false, exact = false, list = false, count = false, newest = false, ignore = true;
  int signal = 15;
  std::wstring pattern;
  for (size_t i = 0; i < args.size(); i++) {
    const std::wstring& a = args[i];
    if (a == L"-u" || a == L"-U" || a == L"-t" || a == L"-P" || a == L"-s") { i++; continue; }
    if (a == L"--full") full = true;
    else if (a == L"--exact") exact = true;
    else if (a.starts_with(L"--") && a.size() > 2) continue;
    else if (a == L"--") continue;
    else if (a.size() > 1 && a[0] == L'-') {
      if (iswdigit(a[1])) { signal = _wtoi(a.c_str() + 1); continue; }
      if (iswupper(a[1])) continue; // -TERM, -KILL, -SIGUSR1
      for (const wchar_t c : a.substr(1)) {
        if (c == L'f') full = true;
        else if (c == L'x') exact = true;
        else if (c == L'l' || c == L'a') list = true;
        else if (c == L'c') count = true;
        else if (c == L'n') newest = true;
      }
    } else pattern = a;
  }
  if (pattern.empty()) return fail(end ? "Usage: pkill [-f] [-x] <pattern>" : "Usage: pgrep [-f] [-x] [-a] <pattern>", 2);
  std::wregex match;
  try {
    match = std::wregex(pattern, ignore ? std::regex::icase | std::regex::ECMAScript : std::regex::ECMAScript);
  } catch (const std::regex_error&) {
    return fail("not a pattern: " + utf8(pattern), 2);
  }
  DWORD session = 0, own = 0;
  ProcessIdToSessionId(GetCurrentProcessId(), &session);
  std::vector<PROCESSENTRY32W> all;
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W entry{sizeof entry};
  for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) all.push_back(entry);
  CloseHandle(snapshot);
  // Not this program nor those that started it, whose command lines hold the pattern too.
  std::set<DWORD> mine;
  for (own = GetCurrentProcessId(); own && mine.insert(own).second;) {
    const auto at = std::find_if(all.begin(), all.end(), [&](const auto& p) { return p.th32ProcessID == own; });
    own = at == all.end() ? 0 : at->th32ParentProcessID;
  }
  std::vector<std::string> found;
  for (const auto& p : all) {
    DWORD where = 0;
    if (mine.count(p.th32ProcessID) || !ProcessIdToSessionId(p.th32ProcessID, &where) || where != session) continue;
    std::wstring name = p.szExeFile;
    if (name.size() > 4 && !_wcsicmp(name.c_str() + name.size() - 4, L".exe")) name.resize(name.size() - 4);
    const std::wstring line = full || list ? commandLine(p.th32ProcessID) : std::wstring();
    const std::wstring& subject = full ? line : name;
    if (!(exact ? std::regex_match(subject, match) : std::regex_search(subject, match))) continue;
    if (end && signal) {
      // The desktop itself is not a plugin's to end.
      if (!_wcsnicmp(name.c_str(), L"winakase", 8) || !_wcsicmp(name.c_str(), L"explorer")) continue;
      const HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, p.th32ProcessID);
      const bool ended = process && TerminateProcess(process, 143);
      if (process) CloseHandle(process);
      if (!ended) continue;
    }
    found.push_back(std::to_string(p.th32ProcessID) + (list ? " " + utf8(line.empty() ? name : line) : ""));
  }
  if (newest && !found.empty()) found = {found.back()};
  if (count) print(std::to_string(found.size()) + "\n");
  else if (!end)
    for (const auto& f : found) print(f + "\n");
  return found.empty() ? 1 : 0;
}

// ping [-c count] [-W seconds] [-i seconds] [-n] [-q] <host>, saying what Linux's says.
int ping(const Strings& args) {
  int count = 4, wait = 1000;
  double pause = 1;
  std::wstring host;
  for (size_t i = 0; i < args.size(); i++) {
    const std::wstring& a = args[i];
    if (a.size() >= 2 && a[0] == L'-' && wcschr(L"cWiwsI", a[1])) {
      const std::wstring value = a.size() > 2 ? a.substr(2) : i + 1 < args.size() ? args[++i] : L"";
      if (a[1] == L'c') count = std::max(_wtoi(value.c_str()), 1);
      else if (a[1] == L'W') wait = std::max(int(_wtof(value.c_str()) * 1000), 1);
      else if (a[1] == L'i') pause = _wtof(value.c_str());
    } else if (a[0] != L'-') host = a;
  }
  if (host.empty()) return fail("Usage: ping [-c count] [-W seconds] <host>", 2);
  WSADATA started;
  if (WSAStartup(MAKEWORD(2, 2), &started)) return 2;
  ADDRINFOW hints{}, *list = nullptr;
  hints.ai_family = AF_INET;
  if (GetAddrInfoW(host.c_str(), nullptr, &hints, &list) || !list) return fail("ping: " + utf8(host) + ": Name or service not known", 2);
  const IN_ADDR to = reinterpret_cast<const sockaddr_in*>(list->ai_addr)->sin_addr;
  FreeAddrInfoW(list);
  char where[INET_ADDRSTRLEN] = {};
  inet_ntop(AF_INET, &to, where, sizeof where);
  const HANDLE icmp = IcmpCreateFile();
  if (icmp == INVALID_HANDLE_VALUE) return 2;
  print("PING " + utf8(host) + " (" + where + ") 56(84) bytes of data.\n");
  int got = 0;
  double least = 1e9, most = 0, sum = 0;
  LARGE_INTEGER frequency;
  QueryPerformanceFrequency(&frequency);
  char line[256];
  for (int i = 1; i <= count; i++) {
    char data[56] = {}, reply[sizeof(ICMP_ECHO_REPLY) + sizeof data + 8];
    LARGE_INTEGER before, after;
    QueryPerformanceCounter(&before);
    const DWORD answers = IcmpSendEcho(icmp, to.s_addr, data, sizeof data, nullptr, reply, sizeof reply, DWORD(wait));
    QueryPerformanceCounter(&after);
    const auto* echo = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply);
    if (answers && echo->Status == IP_SUCCESS) {
      const double measured = double(after.QuadPart - before.QuadPart) * 1000 / double(frequency.QuadPart), ms = echo->RoundTripTime >= 10 ? echo->RoundTripTime : measured;
      std::snprintf(line, sizeof line, "64 bytes from %s: icmp_seq=%d ttl=%d time=%.1f ms\n", where, i, int(echo->Options.Ttl), ms);
      print(line);
      got++;
      sum += ms;
      least = std::min(least, ms);
      most = std::max(most, ms);
    }
    if (i < count) Sleep(DWORD(std::max(pause, 0.2) * 1000));
  }
  IcmpCloseHandle(icmp);
  std::snprintf(line, sizeof line, "\n--- %s ping statistics ---\n%d packets transmitted, %d received, %d%% packet loss, time 0ms\n", utf8(host).c_str(), count, got, (count - got) * 100 / count);
  print(line);
  if (got) {
    std::snprintf(line, sizeof line, "rtt min/avg/max/mdev = %.3f/%.3f/%.3f/0.000 ms\n", least, sum / got, most);
    print(line);
  }
  return got ? 0 : 1;
}

// secret-tool store --label=<label> <attribute> <value>... | lookup ... | clear ...
// In Windows' Credential Manager, for this user on this machine.
int secret(const Strings& args) {
  std::wstring label = L"secret";
  std::vector<std::wstring> pairs;
  Strings words;
  for (size_t i = 1; i < args.size(); i++) {
    if (args[i].starts_with(L"--label=")) label = args[i].substr(8);
    else if (args[i] == L"--label" && i + 1 < args.size()) label = args[++i];
    else if (!args[i].starts_with(L"--")) words.push_back(args[i]);
  }
  for (size_t i = 0; i + 1 < words.size(); i += 2) pairs.push_back(words[i] + L"=" + words[i + 1]);
  if (args.empty() || pairs.empty() || words.size() % 2) return fail("Usage: secret-tool store --label=<label> <attribute> <value> ... | lookup <attribute> <value> ... | clear <attribute> <value> ...", 2);
  std::sort(pairs.begin(), pairs.end());
  std::wstring target = L"secret-tool:";
  for (const auto& p : pairs) target += p + L";";
  if (args[0] == L"lookup") {
    PCREDENTIALW found = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &found)) return 1;
    print(std::string(reinterpret_cast<const char*>(found->CredentialBlob), found->CredentialBlobSize));
    CredFree(found);
    return 0;
  }
  if (args[0] == L"clear") return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) ? 0 : 1;
  if (args[0] == L"store") {
    std::string value;
    for (int c; (c = std::getchar()) != EOF;) value += char(c);
    if (!value.empty() && value.back() == '\n') value.pop_back();
    if (!value.empty() && value.back() == '\r') value.pop_back();
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = target.data();
    credential.Comment = label.data();
    credential.CredentialBlob = reinterpret_cast<BYTE*>(value.data());
    credential.CredentialBlobSize = DWORD(value.size());
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&credential, 0) ? 0 : fail("Windows did not keep the secret (" + std::to_string(GetLastError()) + ")");
  }
  return fail("secret-tool: only store, lookup and clear work on Windows", 2);
}

// A sound file, through Windows' own player. Linux's themes have .oga, which it can't open.
int play(const Strings& args) {
  std::wstring file;
  for (const auto& a : args) if (a[0] != L'-') file = a;
  wchar_t path[MAX_PATH] = {};
  if (file.empty() || !GetFullPathNameW(file.c_str(), MAX_PATH, path, nullptr) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return fail("Usage: pw-play <file>", 2);
  if (wcschr(path, L'"')) return 2;
  if (mciSendStringW((std::wstring(L"open \"") + path + L"\" alias sound").c_str(), nullptr, 0, nullptr) && mciSendStringW((std::wstring(L"open \"") + path + L"\" type mpegvideo alias sound").c_str(), nullptr, 0, nullptr))
    return fail("Windows can't play " + utf8(path));
  mciSendStringW(L"play sound wait", nullptr, 0, nullptr);
  mciSendStringW(L"close sound", nullptr, 0, nullptr);
  return 0;
}

} // namespace

int linuxTool(const std::string& name, const Strings& args) {
  if (name == "pgrep" || name == "pkill") return processes(args, name == "pkill");
  if (name == "ping") return ping(args);
  if (name == "secret-tool") return secret(args);
  if (name == "pw-play") return play(args);
  return 2;
}

} // namespace winakase::own
