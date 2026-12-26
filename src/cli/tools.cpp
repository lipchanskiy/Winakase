// Linux programs that plugins and scripts call and Git's bash lacks, as much of each as they
// use: pgrep, pkill, ping, secret-tool, pw-play, inotifywait. windows/tools-bin leads here.

#include "../input_devices.h"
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
#include <cctype>
#include <cstdio>
#include <map>
#include <memory>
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

// inotifywait [-m] [-q] [-r] [-t seconds] [-e event[,event]] [--format f] <path...>
struct Watched {
  std::wstring dir, only; // `only`: one file of it
  std::string shown;      // as it is written out, /c/...
  HANDLE handle = INVALID_HANDLE_VALUE;
  OVERLAPPED io{};
  std::vector<DWORD> buffer = std::vector<DWORD>(16384);
  bool read(bool deep) {
    return ReadDirectoryChangesW(handle, buffer.data(), DWORD(buffer.size() * sizeof(DWORD)), deep,
                                 FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE, nullptr, &io, nullptr);
  }
};

int watch(const Strings& args) {
  bool monitor = false, quiet = false, deep = false;
  ULONGLONG until = 0;
  std::string format = "%w %e %f";
  std::set<std::string> wanted;
  std::vector<std::unique_ptr<Watched>> all;
  for (size_t i = 0; i < args.size(); i++) {
    const std::wstring& a = args[i];
    const auto value = [&](const wchar_t* name) -> std::wstring { // --name=x or the next word
      const std::wstring with = std::wstring(name) + L"=";
      if (a.rfind(with, 0) == 0) return a.substr(with.size());
      return i + 1 < args.size() ? args[++i] : L"";
    };
    if (a == L"--monitor") monitor = true;
    else if (a == L"--quiet") quiet = true;
    else if (a == L"--recursive") deep = true;
    else if (a == L"-e" || a.rfind(L"--event", 0) == 0) {
      std::string list = utf8(value(L"--event")) + ',';
      for (size_t at = 0, end; (end = list.find(',', at)) != std::string::npos; at = end + 1) wanted.insert(list.substr(at, end - at));
    } else if (a.rfind(L"--format", 0) == 0) format = utf8(value(L"--format"));
    else if (a == L"-t" || a.rfind(L"--timeout", 0) == 0) until = GetTickCount64() + ULONGLONG(_wtoi(value(L"--timeout").c_str())) * 1000;
    else if (a.size() > 1 && a[0] == L'-' && a[1] != L'-') {
      for (const wchar_t c : a.substr(1)) {
        if (c == L'm') monitor = true;
        else if (c == L'q') quiet = true;
        else if (c == L'r') deep = true;
        else return fail("inotifywait: -" + utf8(std::wstring(1, c)) + " is not supported on Windows");
      }
    } else if (a[0] == L'-') return fail("inotifywait: " + utf8(a) + " is not supported on Windows");
    else {
      auto w = std::make_unique<Watched>();
      std::wstring path = a;
      std::replace(path.begin(), path.end(), L'\\', L'/');
      const DWORD is = GetFileAttributesW(path.c_str());
      if (is == INVALID_FILE_ATTRIBUTES) return fail("Couldn't watch " + utf8(a) + ": No such file or directory");
      w->dir = path;
      if (!(is & FILE_ATTRIBUTE_DIRECTORY)) {
        const size_t cut = path.rfind(L'/');
        w->only = cut == std::wstring::npos ? path : path.substr(cut + 1);
        w->dir = cut == std::wstring::npos ? L"." : path.substr(0, cut + 1);
      }
      w->shown = utf8(path);
      if (w->shown.size() > 1 && w->shown[1] == ':') w->shown = std::string("/") + char(std::tolower(w->shown[0])) + w->shown.substr(2);
      if (w->only.empty() && w->shown.back() != '/') w->shown += '/';
      w->handle = CreateFileW(w->dir.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
      w->io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      if (w->handle == INVALID_HANDLE_VALUE || !w->read(deep)) return fail("Couldn't watch " + utf8(a));
      all.push_back(std::move(w));
    }
  }
  if (all.empty() || all.size() > 60) return fail("No files specified to watch!");
  if (!quiet) std::fputs("Setting up watches.\nWatches established.\n", stderr);

  bool told = false;
  const auto tell = [&](const Watched& w, const std::string& file, const char* event) {
    std::string name = event; // CLOSE_WRITE is asked for as close_write, or close
    for (char& c : name) c = char(std::tolower(c));
    if (!wanted.empty() && !wanted.count(name) && !(name == "close_write" && wanted.count("close")) && !(name.rfind("moved", 0) == 0 && wanted.count("move"))) return;
    if (told && !monitor) return;
    std::string line;
    for (size_t i = 0; i < format.size(); i++) {
      if (format[i] == '%' && i + 1 < format.size()) {
        const char c = format[++i];
        line += c == 'w' ? w.shown : c == 'f' ? (w.only.empty() ? file : "") : c == 'e' ? event : c == '%' ? "%" : "";
      } else if (format[i] == '\\' && i + 1 < format.size() && format[i + 1] == 'n') line += '\n', i++;
      else line += format[i];
    }
    print(line + '\n');
    std::fflush(stdout);
    told = true;
  };
  // Windows says a file changed, not that its writer is done: it is when nobody has it open to write.
  std::map<std::pair<const Watched*, std::wstring>, ULONGLONG> written;
  std::vector<HANDLE> events;
  for (const auto& w : all) events.push_back(w->io.hEvent);
  const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  while (!(told && !monitor)) {
    if (until && GetTickCount64() >= until) return 2;
    const DWORD got = WaitForMultipleObjects(DWORD(events.size()), events.data(), FALSE, written.empty() ? 1000 : 30);
    if (got == WAIT_TIMEOUT && GetFileType(out) == FILE_TYPE_PIPE) { // whoever reads has gone
      DWORD none = 0;
      if (!WriteFile(out, "", 0, &none, nullptr) && (GetLastError() == ERROR_NO_DATA || GetLastError() == ERROR_BROKEN_PIPE)) return 0;
    }
    if (got < WAIT_OBJECT_0 + events.size()) {
      Watched& w = *all[got - WAIT_OBJECT_0];
      DWORD size = 0;
      if (!GetOverlappedResult(w.handle, &w.io, &size, FALSE)) return 1;
      ResetEvent(w.io.hEvent);
      for (const char* at = reinterpret_cast<const char*>(w.buffer.data()); size;) {
        const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(at);
        std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
        std::replace(name.begin(), name.end(), L'\\', L'/');
        if (w.only.empty() || !_wcsicmp(w.only.c_str(), name.c_str())) {
          const std::string file = utf8(name);
          const DWORD is = GetFileAttributesW((w.dir + L'/' + name).c_str());
          const bool folder = is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY);
          switch (info->Action) {
          case FILE_ACTION_ADDED: tell(w, file, "CREATE"); if (!folder) written[{&w, name}] = GetTickCount64(); break;
          case FILE_ACTION_REMOVED: written.erase({&w, name}); tell(w, file, "DELETE"); break;
          case FILE_ACTION_RENAMED_OLD_NAME: written.erase({&w, name}); tell(w, file, "MOVED_FROM"); break;
          case FILE_ACTION_RENAMED_NEW_NAME: tell(w, file, "MOVED_TO"); break;
          case FILE_ACTION_MODIFIED: if (!folder) { tell(w, file, "MODIFY"); written[{&w, name}] = GetTickCount64(); } break;
          }
        }
        if (!info->NextEntryOffset) break;
        at += info->NextEntryOffset;
      }
      if (!w.read(deep)) return 1;
    }
    for (auto it = written.begin(); it != written.end();) {
      if (GetTickCount64() - it->second < 40) { ++it; continue; }
      const auto [w, name] = it->first;
      const HANDLE file = CreateFileW((w->dir + L'/' + name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
      if (file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION && GetTickCount64() - it->second < 60000) { ++it; continue; }
      if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
        tell(*w, utf8(name), "CLOSE_WRITE");
      }
      it = written.erase(it);
    }
  }
  return 0;
}

} // namespace

int linuxTool(const std::string& name, const Strings& args) {
  if (name == "inotifywait") return watch(args);
  if (name == "pgrep" || name == "pkill") return processes(args, name == "pkill");
  if (name == "ping") return ping(args);
  if (name == "secret-tool") return secret(args);
  if (name == "pw-play") return play(args);
  if (name == "omarchy-hw-touchpad" || name == "omarchy-hw-touchscreen") {
    if (!(name == "omarchy-hw-touchpad" ? hasTouchpad() : hasTouchscreen())) return 1;
    std::puts(name == "omarchy-hw-touchpad" ? "touchpad" : "touchscreen");
    return 0;
  }
  if (name == "winakase-touchpad-haptics") {
    const UINT strength = args.size() == 1 ? hapticStrength(args[0]) : 0;
    if (!strength) return std::fputs("Usage: winakase-touchpad-haptics <low|mid|high>\n", stderr), 2;
    Touchpad pad;
    if (!pad.read() || !pad.feedback) return std::fputs("This touchpad doesn't answer a press by itself.\n", stderr), 1;
    pad.feedbackIntensity = strength;
    return pad.write() ? 0 : 1;
  }
  return 2;
}

} // namespace winakase::own
