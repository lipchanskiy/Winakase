#pragma once

// The PATH a running program has is of the moment it was started. What was installed since
// is in the account's own, which Windows keeps in the registry (there is no API for it).

#include <algorithm>
#include <string>

#include <windows.h>

namespace winakase {

inline const struct { HKEY root; const wchar_t* key; } kAccountPaths[] = {
    {HKEY_CURRENT_USER, L"Environment"},
    {HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"}};

// `path` with the folders of the account's PATH it doesn't have yet at its end.
inline std::wstring withAccountPath(std::wstring path) {
  const auto trimmed = [](std::wstring folder) {
    while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
    return folder;
  };
  const auto each = [](const std::wstring& list, auto&& f) {
    for (size_t at = 0; at <= list.size();) {
      const size_t end = std::min(list.find(L';', at), list.size());
      if (end > at) f(list.substr(at, end - at));
      at = end + 1;
    }
  };
  for (const auto& [root, key] : kAccountPaths) {
    DWORD bytes = 0;
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS || !bytes) continue;
    std::wstring more(bytes / sizeof(wchar_t) + 1, L'\0');
    bytes = DWORD(more.size() * sizeof(wchar_t));
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ, nullptr, more.data(), &bytes) != ERROR_SUCCESS) continue;
    more.resize(wcslen(more.c_str()));
    each(more, [&](const std::wstring& folder) {
      bool there = false;
      each(path, [&](const std::wstring& known) { there = there || _wcsicmp(trimmed(known).c_str(), trimmed(folder).c_str()) == 0; });
      if (!there) path += (path.empty() || path.back() == L';' ? L"" : L";") + folder;
    });
  }
  return path;
}

} // namespace winakase
