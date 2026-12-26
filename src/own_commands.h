#pragma once

// Omarchy's commands that winakase.exe answers itself (`winakase --own <command>`, src/cli/own.h):
// what they need is Windows' own, and neither bash nor the running shell.

#include <winsock2.h>

#include <windows.h>

#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>

#include <string>
#include <vector>

namespace winakase {

inline constexpr const char* kOwnCommands[] = {
    "omarchy-network-status", "omarchy-network-wifi",    "omarchy-network-wifi-connected", "omarchy-network-band",      "omarchy-network-password",
    "omarchy-network-qr",     "omarchy-network-ethernet", "omarchy-restart-wifi",           "omarchy-network-speedtest", "omarchy-disk-speedtest",
    "omarchy-dns",
    // Linux's own (src/cli/tools.cpp)
    "pgrep", "pkill", "ping", "secret-tool", "pw-play", "inotifywait",
    "omarchy-hw-touchpad", "omarchy-hw-touchscreen", "winakase-touchpad-haptics",
};

// The machine's own Wi-Fi and wired adapters: not a VPN's, a virtual machine's or a phone's.
inline std::vector<MIB_IF_ROW2> hardwareAdapters() {
  std::vector<MIB_IF_ROW2> found;
  PMIB_IF_TABLE2 table = nullptr;
  if (GetIfTable2Ex(MibIfTableNormal, &table) != NO_ERROR) return found;
  for (ULONG i = 0; i < table->NumEntries; i++) {
    const MIB_IF_ROW2& row = table->Table[i];
    if (row.InterfaceAndOperStatusFlags.HardwareInterface && !row.InterfaceAndOperStatusFlags.FilterInterface &&
        (row.Type == IF_TYPE_ETHERNET_CSMACD || row.Type == IF_TYPE_IEEE80211) && !wcsstr(row.Description, L"Bluetooth"))
      found.push_back(row);
  }
  FreeMibTable(table);
  return found;
}

// The DNS servers somebody has set by hand, empty when the network's own are used.
inline std::wstring dnsServers(const GUID& adapter, bool v6) {
  DNS_INTERFACE_SETTINGS settings{};
  settings.Version = DNS_INTERFACE_SETTINGS_VERSION1;
  settings.Flags = v6 ? DNS_SETTING_IPV6 : 0;
  if (GetInterfaceDnsSettings(adapter, &settings) != NO_ERROR) return {};
  std::wstring servers = settings.NameServer ? settings.NameServer : L"";
  FreeInterfaceDnsSettings(&settings);
  return servers;
}

// As omarchy-dns names them.
inline const char* dnsProvider() {
  std::wstring servers;
  for (const int up : {1, 0}) { // the adapter in use speaks first
    for (const MIB_IF_ROW2& row : hardwareAdapters()) {
      if ((row.OperStatus == IfOperStatusUp) != bool(up) || !servers.empty()) continue;
      servers = dnsServers(row.InterfaceGuid, false);
      if (servers.empty()) servers = dnsServers(row.InterfaceGuid, true);
      if (servers.empty() && up) return "DHCP";
    }
  }
  const auto has = [&](const wchar_t* server) { return servers.find(server) != std::wstring::npos; };
  if (servers.empty()) return "DHCP";
  if (has(L"1.1.1.1") || has(L"2606:4700:4700::1111")) return "Cloudflare";
  if (has(L"8.8.8.8") || has(L"2001:4860:4860::8888")) return "Google";
  if (has(L"223.5.5.5") || has(L"2400:3200::1")) return "AliDNS";
  return "Custom";
}

} // namespace winakase
