// Winakase.scr: what Windows starts as its screensaver. Windows remembers it by its path, and
// a package's folder has the version in its name. So this small file lives in Winakase's own
// folder (the shell puts it there, qs/screensaver.cpp), finds the present Winakase and has it
// draw. It stays as long as that does: Windows locks the computer, if told to, when it ends.
//   /s   show    /p <window>   the small picture in Windows' settings    /c, nothing   settings

#include <windows.h>
#include <appmodel.h>

#include <string>
#include <vector>

namespace {

std::wstring folder() {
  std::wstring path(32768, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
  return path.substr(0, path.find_last_of(L'\\'));
}

// The lines the shell left beside this file: the package's family or the program's folder, HOME.
std::vector<std::wstring> lines(const std::wstring& file) {
  std::vector<std::wstring> all;
  const HANDLE in = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (in == INVALID_HANDLE_VALUE) return all;
  char bytes[8192];
  DWORD size = 0;
  if (!ReadFile(in, bytes, sizeof(bytes), &size, nullptr)) size = 0;
  CloseHandle(in);
  std::wstring text(size, L'\0');
  text.resize(size ? size_t(MultiByteToWideChar(CP_UTF8, 0, bytes, int(size), text.data(), int(size))) : 0);
  for (size_t at = 0, end; (end = text.find(L'\n', at)) != std::wstring::npos; at = end + 1) all.push_back(text.substr(at, end - at));
  return all;
}

std::wstring packageFolder(const std::wstring& family) {
  UINT32 count = 0, length = 0;
  if (GetPackagesByPackageFamily(family.c_str(), &count, nullptr, &length, nullptr) != ERROR_INSUFFICIENT_BUFFER || !count) return {};
  std::vector<PWSTR> names(count);
  std::vector<wchar_t> text(length);
  if (GetPackagesByPackageFamily(family.c_str(), &count, names.data(), &length, text.data()) != ERROR_SUCCESS || !count) return {};
  wchar_t path[1024];
  length = 1024;
  return GetPackagePathByFullName(names[0], &length, path) == ERROR_SUCCESS ? path : std::wstring();
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, wchar_t* words, int) {
  std::wstring line = words;
  line.erase(0, line.find_first_not_of(L" \"") == std::wstring::npos ? line.size() : line.find_first_not_of(L" \""));
  const wchar_t what = line.size() > 1 && (line[0] == L'/' || line[0] == L'-') ? wchar_t(towlower(line[1])) : L'c';
  const size_t digits = line.find_first_of(L"0123456789");
  const std::wstring window = digits == std::wstring::npos ? L"" : line.substr(digits, line.find_first_not_of(L"0123456789", digits) - digits);
  if (what != L's' && what != L'p') {
    MessageBoxW(what == L'c' && !window.empty() ? HWND(UINT_PTR(_wcstoui64(window.c_str(), nullptr, 10))) : nullptr,
                L"The text and its picture are changed in Winakase's menu: Appearance \x203a Branding \x203a Screensaver.\n\nThe colours are the theme's.", L"Winakase",
                MB_OK | MB_ICONINFORMATION);
    return 0;
  }
  if (what == L'p' && window.empty()) return 2;
  const std::wstring own = folder();
  const std::vector<std::wstring> where = lines(own + L"\\screensaver.txt");
  if (where.size() < 2) return 1;
  const bool path = where[0].find(L'\\') != std::wstring::npos;
  const std::wstring program = (path ? where[0] : packageFolder(where[0])) + L"\\winakase-shell.exe";
  SetEnvironmentVariableW(L"WINAKASE_DATA", own.c_str());
  SetEnvironmentVariableW(L"WINAKASE_HOME", where[1].c_str());
  // It ends when this process does: Windows ends the small picture's that way.
  std::wstring command = L"\"" + program + L"\" --screensaver " + std::to_wstring(GetCurrentProcessId()) + (what == L'p' ? L" " + window : L"");
  STARTUPINFOW start{};
  start.cb = sizeof(start);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process)) return 1;
  AllowSetForegroundWindow(process.dwProcessId);
  WaitForSingleObject(process.hProcess, INFINITE);
  return 0;
}
