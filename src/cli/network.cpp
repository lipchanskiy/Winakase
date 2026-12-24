// Omarchy's network commands on Windows: Native WiFi, IP Helper and its DNS settings. The
// output is what Omarchy's own scripts print, which its panels read.

#include "own.h"

#include "../own_commands.h"

#include <windows.h>

#include <ws2tcpip.h>

#include <icmpapi.h>
#include <shellapi.h>
#include <wlanapi.h>

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <map>
#include <thread>

namespace winakase::own {

std::string utf8(const std::wstring& text) {
  std::string out(size_t(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()), nullptr, nullptr);
  return out;
}

void print(const std::string& text) {
  std::fwrite(text.data(), 1, text.size(), stdout);
  std::fflush(stdout);
}

int fail(const std::string& why, int code) {
  std::fputs((why + "\n").c_str(), stderr);
  return code;
}

namespace {

std::wstring wide(const std::string& text) {
  std::wstring out(size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()));
  return out;
}

std::string json(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') (out += '\\') += c;
    else if (uint8_t(c) < 32) {
      char code[8];
      std::snprintf(code, sizeof code, "\\u%04x", c);
      out += code;
    } else out += c;
  }
  return out + '"';
}

std::string join(const std::vector<std::string>& items, const char* between) {
  std::string out;
  for (const auto& item : items) out += (out.empty() ? "" : between) + item;
  return out;
}

std::string jsonList(std::vector<std::string> items) {
  for (auto& item : items) item = json(item);
  return "[" + join(items, ", ") + "]";
}

std::string address(const SOCKADDR_INET& a) {
  char text[INET6_ADDRSTRLEN] = {};
  if (a.si_family == AF_INET6) inet_ntop(AF_INET6, &a.Ipv6.sin6_addr, text, sizeof text);
  else inet_ntop(AF_INET, &a.Ipv4.sin_addr, text, sizeof text);
  return text;
}

std::string windowsError(DWORD code) {
  wchar_t text[512] = {};
  FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, text, 512, nullptr);
  std::string out = utf8(text);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

// ---------------------------------------------------------------- the way to the internet

struct Route {
  bool ok = false;
  MIB_IF_ROW2 adapter{};
  std::string ip, gateway;
  IN_ADDR gatewayAddress{};
  int prefix = -1;
};

constexpr const char* kProbe = "1.1.1.1";

void describe(Route& route, const SOCKADDR_INET& source) {
  route.ip = address(source);
  MIB_UNICASTIPADDRESS_ROW row{};
  InitializeUnicastIpAddressEntry(&row);
  row.InterfaceLuid = route.adapter.InterfaceLuid;
  row.Address = source;
  if (GetUnicastIpAddressEntry(&row) == NO_ERROR) route.prefix = row.OnLinkPrefixLength;
}

Route internetRoute(const NET_LUID* through = nullptr) {
  Route route;
  SOCKADDR_INET to{}, source{};
  to.si_family = AF_INET;
  inet_pton(AF_INET, kProbe, &to.Ipv4.sin_addr);
  MIB_IPFORWARD_ROW2 best{};
  if (GetBestRoute2(const_cast<NET_LUID*>(through), 0, nullptr, &to, 0, &best, &source) != NO_ERROR) return route;
  route.adapter.InterfaceLuid = best.InterfaceLuid;
  if (GetIfEntry2(&route.adapter) != NO_ERROR || route.adapter.OperStatus != IfOperStatusUp) return route;
  route.gatewayAddress = best.NextHop.Ipv4.sin_addr;
  if (route.gatewayAddress.s_addr) route.gateway = address(best.NextHop);
  describe(route, source);
  route.ok = true;
  return route;
}

// Milliseconds, empty without an answer within a second.
std::string ping(IN_ADDR to) {
  const HANDLE icmp = IcmpCreateFile();
  if (icmp == INVALID_HANDLE_VALUE) return {};
  char data[32] = {}, reply[sizeof(ICMP_ECHO_REPLY) + sizeof data + 8];
  LARGE_INTEGER frequency, before, after;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&before);
  const DWORD answers = IcmpSendEcho(icmp, to.s_addr, data, sizeof data, nullptr, reply, sizeof reply, 1000);
  QueryPerformanceCounter(&after);
  IcmpCloseHandle(icmp);
  const auto* echo = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply);
  if (!answers || echo->Status != IP_SUCCESS) return {};
  // Windows counts whole milliseconds; a router is nearer than that.
  const double measured = double(after.QuadPart - before.QuadPart) * 1000 / double(frequency.QuadPart);
  char text[32];
  std::snprintf(text, sizeof text, "%.1f", echo->RoundTripTime >= 10 ? double(echo->RoundTripTime) : measured);
  return text;
}

// ---------------------------------------------------------------- Wi-Fi

struct Wifi {
  HANDLE wlan = nullptr;
  GUID guid{};
  NET_LUID luid{};
  std::string name; // "Wi-Fi", as Windows has it
  WLAN_INTERFACE_STATE state = wlan_interface_state_not_ready;
  bool connected() const { return state == wlan_interface_state_connected; }

  std::string ssid;
  std::wstring profile;
  BYTE bssid[6] = {};
  int signal = 0;
  double sendMbps = 0;
  DOT11_AUTH_ALGORITHM auth = DOT11_AUTH_ALGO_80211_OPEN;
  DOT11_CIPHER_ALGORITHM cipher = DOT11_CIPHER_ALGO_NONE;
  bool secured = false;

  int mhz = 0, dbm = 0;                      // of the access point in use
  std::map<std::string, std::vector<std::string>> bands; // of each network
  std::vector<WLAN_BSS_ENTRY> points;

  ~Wifi() { if (wlan) WlanCloseHandle(wlan, nullptr); }
};

std::string bandOf(int mhz) {
  if (mhz >= 2400 && mhz < 2500) return "2.4";
  if (mhz >= 4900 && mhz < 5925) return "5";
  if (mhz >= 5925 && mhz < 7125) return "6";
  return {};
}

std::string ssidText(const DOT11_SSID& ssid) { return std::string(reinterpret_cast<const char*>(ssid.ucSSID), std::min<ULONG>(ssid.uSSIDLength, 32)); }

// The interface in use, else the first. False: there is no Wi-Fi here.
bool open(Wifi& wifi) {
  DWORD version = 0;
  if (WlanOpenHandle(2, nullptr, &version, &wifi.wlan) != ERROR_SUCCESS) {
    wifi.wlan = nullptr;
    return false;
  }
  PWLAN_INTERFACE_INFO_LIST list = nullptr;
  if (WlanEnumInterfaces(wifi.wlan, nullptr, &list) != ERROR_SUCCESS) return false;
  bool found = false;
  for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
    const auto& info = list->InterfaceInfo[i];
    if (found && info.isState != wlan_interface_state_connected) continue;
    wifi.guid = info.InterfaceGuid;
    wifi.state = info.isState;
    found = true;
    if (wifi.connected()) break;
  }
  WlanFreeMemory(list);
  if (!found) return false;
  wchar_t alias[IF_MAX_STRING_SIZE + 1] = {};
  if (ConvertInterfaceGuidToLuid(&wifi.guid, &wifi.luid) == NO_ERROR && ConvertInterfaceLuidToAlias(&wifi.luid, alias, IF_MAX_STRING_SIZE) == NO_ERROR) wifi.name = utf8(alias);

  DWORD size = 0;
  PWLAN_CONNECTION_ATTRIBUTES now = nullptr;
  if (wifi.connected() && WlanQueryInterface(wifi.wlan, &wifi.guid, wlan_intf_opcode_current_connection, nullptr, &size, reinterpret_cast<PVOID*>(&now), nullptr) == ERROR_SUCCESS) {
    const auto& link = now->wlanAssociationAttributes;
    wifi.ssid = ssidText(link.dot11Ssid);
    wifi.profile = now->strProfileName;
    std::copy(std::begin(link.dot11Bssid), std::end(link.dot11Bssid), wifi.bssid);
    wifi.signal = int(link.wlanSignalQuality);
    wifi.sendMbps = link.ulTxRate / 1000.0;
    wifi.auth = now->wlanSecurityAttributes.dot11AuthAlgorithm;
    wifi.cipher = now->wlanSecurityAttributes.dot11CipherAlgorithm;
    wifi.secured = now->wlanSecurityAttributes.bSecurityEnabled;
    WlanFreeMemory(now);
  }
  return true;
}

// The access points around, as the last scan saw them.
void readPoints(Wifi& wifi) {
  PWLAN_BSS_LIST list = nullptr;
  if (WlanGetNetworkBssList(wifi.wlan, &wifi.guid, nullptr, dot11_BSS_type_any, FALSE, nullptr, &list) != ERROR_SUCCESS) return;
  for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
    const auto& point = list->wlanBssEntries[i];
    wifi.points.push_back(point);
    const int mhz = int(point.ulChCenterFrequency / 1000);
    const std::string band = bandOf(mhz);
    auto& bands = wifi.bands[ssidText(point.dot11Ssid)];
    if (!band.empty() && std::find(bands.begin(), bands.end(), band) == bands.end()) bands.push_back(band);
    if (wifi.connected() && std::equal(std::begin(wifi.bssid), std::end(wifi.bssid), std::begin(point.dot11Bssid))) {
      wifi.mhz = mhz;
      wifi.dbm = int(point.lRssi);
    }
  }
  for (auto& entry : wifi.bands) std::sort(entry.second.begin(), entry.second.end());
  WlanFreeMemory(list);
}

// 1 on, 0 off, -1 not known.
int radio(Wifi& wifi) {
  DWORD size = 0;
  PWLAN_RADIO_STATE state = nullptr;
  if (WlanQueryInterface(wifi.wlan, &wifi.guid, wlan_intf_opcode_radio_state, nullptr, &size, reinterpret_cast<PVOID*>(&state), nullptr) != ERROR_SUCCESS) return -1;
  int on = 0;
  for (DWORD i = 0; i < state->dwNumberOfPhys; i++)
    if (state->PhyRadioState[i].dot11SoftwareRadioState == dot11_radio_state_on && state->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_on) on = 1;
  WlanFreeMemory(state);
  return on;
}

DWORD setRadio(Wifi& wifi, bool on) {
  DWORD size = 0, result = ERROR_SUCCESS;
  PWLAN_RADIO_STATE state = nullptr;
  if ((result = WlanQueryInterface(wifi.wlan, &wifi.guid, wlan_intf_opcode_radio_state, nullptr, &size, reinterpret_cast<PVOID*>(&state), nullptr)) != ERROR_SUCCESS) return result;
  for (DWORD i = 0; i < state->dwNumberOfPhys; i++) {
    WLAN_PHY_RADIO_STATE phy = state->PhyRadioState[i];
    phy.dot11SoftwareRadioState = on ? dot11_radio_state_on : dot11_radio_state_off;
    if (const DWORD r = WlanSetInterface(wifi.wlan, &wifi.guid, wlan_intf_opcode_radio_state, sizeof phy, &phy, nullptr); r != ERROR_SUCCESS) result = r;
  }
  WlanFreeMemory(state);
  return result;
}

// ---- events

struct Waiting {
  GUID guid{};
  HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  bool scan = false;
  DWORD reason = WLAN_REASON_CODE_UNKNOWN;
};

void WINAPI happened(PWLAN_NOTIFICATION_DATA data, PVOID context) {
  auto* waiting = static_cast<Waiting*>(context);
  if (data->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM || !IsEqualGUID(data->InterfaceGuid, waiting->guid)) return;
  if (waiting->scan) {
    if (data->NotificationCode == wlan_notification_acm_scan_complete || data->NotificationCode == wlan_notification_acm_scan_fail) SetEvent(waiting->done);
  } else if (data->NotificationCode == wlan_notification_acm_connection_complete || data->NotificationCode == wlan_notification_acm_connection_attempt_fail) {
    waiting->reason = static_cast<const WLAN_CONNECTION_NOTIFICATION_DATA*>(data->pData)->wlanReasonCode;
    SetEvent(waiting->done);
  }
}

void scan(Wifi& wifi) {
  Waiting waiting;
  waiting.guid = wifi.guid;
  waiting.scan = true;
  WlanRegisterNotification(wifi.wlan, WLAN_NOTIFICATION_SOURCE_ACM, FALSE, happened, &waiting, nullptr, nullptr);
  if (WlanScan(wifi.wlan, &wifi.guid, nullptr, nullptr, nullptr) == ERROR_SUCCESS) WaitForSingleObject(waiting.done, 5000);
  WlanRegisterNotification(wifi.wlan, WLAN_NOTIFICATION_SOURCE_NONE, FALSE, nullptr, nullptr, nullptr, nullptr);
  CloseHandle(waiting.done);
}

// Empty when connected, else why not.
std::string connect(Wifi& wifi, const std::wstring& profile, PDOT11_BSSID_LIST points = nullptr) {
  Waiting waiting;
  waiting.guid = wifi.guid;
  WlanRegisterNotification(wifi.wlan, WLAN_NOTIFICATION_SOURCE_ACM, FALSE, happened, &waiting, nullptr, nullptr);
  WLAN_CONNECTION_PARAMETERS how{};
  how.wlanConnectionMode = wlan_connection_mode_profile;
  how.strProfile = profile.c_str();
  how.pDesiredBssidList = points;
  how.dot11BssType = dot11_BSS_type_infrastructure;
  std::string why;
  if (const DWORD result = WlanConnect(wifi.wlan, &wifi.guid, &how, nullptr); result != ERROR_SUCCESS) why = windowsError(result);
  else if (WaitForSingleObject(waiting.done, 28000) != WAIT_OBJECT_0) why = "The network does not answer";
  else if (waiting.reason != WLAN_REASON_CODE_SUCCESS) {
    wchar_t text[512] = {};
    WlanReasonCodeToString(waiting.reason, 512, text, nullptr);
    why = utf8(text);
    // The panel asks for the password again when it reads this.
    if (waiting.reason >= WLAN_REASON_CODE_MSMSEC_CONNECT_BASE && waiting.reason <= WLAN_REASON_CODE_MSMSEC_MAX) why = "Secrets were required, but the password is not right: " + why;
  }
  WlanRegisterNotification(wifi.wlan, WLAN_NOTIFICATION_SOURCE_NONE, FALSE, nullptr, nullptr, nullptr, nullptr);
  CloseHandle(waiting.done);
  return why;
}

// ---- saved networks

std::wstring xmlEscape(const std::wstring& text) {
  std::wstring out;
  for (const wchar_t c : text) {
    switch (c) {
    case L'&': out += L"&amp;"; break;
    case L'<': out += L"&lt;"; break;
    case L'>': out += L"&gt;"; break;
    case L'"': out += L"&quot;"; break;
    case L'\'': out += L"&apos;"; break;
    default: out += c;
    }
  }
  return out;
}

std::wstring xmlValue(const std::wstring& xml, const std::wstring& tag, size_t from = 0) {
  const size_t at = xml.find(L"<" + tag + L">", from), end = at == std::wstring::npos ? at : xml.find(L"</" + tag + L">", at);
  if (end == std::wstring::npos) return {};
  std::wstring value = xml.substr(at + tag.size() + 2, end - at - tag.size() - 2);
  for (const auto& [code, c] : {std::pair{L"&lt;", L"<"}, {L"&gt;", L">"}, {L"&quot;", L"\""}, {L"&apos;", L"'"}, {L"&amp;", L"&"}})
    for (size_t i = 0; (i = value.find(code, i)) != std::wstring::npos; i++) value.replace(i, wcslen(code), c);
  return value;
}

std::wstring profileXml(Wifi& wifi, const std::wstring& name, bool withKey = false) {
  LPWSTR xml = nullptr;
  DWORD flags = withKey ? WLAN_PROFILE_GET_PLAINTEXT_KEY : 0, access = 0;
  if (WlanGetProfile(wifi.wlan, &wifi.guid, name.c_str(), nullptr, &xml, &flags, &access) != ERROR_SUCCESS) return {};
  std::wstring out = xml;
  WlanFreeMemory(xml);
  return out;
}

std::string profileSsid(const std::wstring& xml) {
  const size_t at = xml.find(L"<SSID>");
  if (at == std::wstring::npos) return {};
  const std::wstring hex = xmlValue(xml, L"hex", at);
  if (hex.empty()) return utf8(xmlValue(xml, L"name", at));
  std::string out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) out += char(std::wcstoul(hex.substr(i, 2).c_str(), nullptr, 16));
  return out;
}

struct Saved {
  std::wstring name;
  std::string ssid;
  bool automatic = false;
};

std::vector<Saved> savedNetworks(Wifi& wifi) {
  std::vector<Saved> out;
  PWLAN_PROFILE_INFO_LIST list = nullptr;
  if (WlanGetProfileList(wifi.wlan, &wifi.guid, nullptr, &list) != ERROR_SUCCESS) return out;
  for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
    const std::wstring name = list->ProfileInfo[i].strProfileName, xml = profileXml(wifi, name);
    out.push_back({name, xml.empty() ? utf8(name) : profileSsid(xml), xmlValue(xml, L"connectionMode") == L"auto"});
  }
  WlanFreeMemory(list);
  return out;
}

const char* securityName(DOT11_AUTH_ALGORITHM auth, bool secured) {
  switch (auth) {
  case DOT11_AUTH_ALGO_80211_OPEN:
  case DOT11_AUTH_ALGO_80211_SHARED_KEY: return secured ? "WEP" : "open";
  case DOT11_AUTH_ALGO_WPA: return "WPA Enterprise";
  case DOT11_AUTH_ALGO_WPA_PSK: return "WPA";
  case DOT11_AUTH_ALGO_RSNA: return "WPA2 Enterprise";
  case DOT11_AUTH_ALGO_RSNA_PSK: return "WPA2";
  case DOT11_AUTH_ALGO_WPA3_SAE: return "WPA3";
  case DOT11_AUTH_ALGO_WPA3:
  case DOT11_AUTH_ALGO_WPA3_ENT: return "WPA3 Enterprise";
  case DOT11_AUTH_ALGO_OWE: return "OWE";
  default: return "unknown";
  }
}

bool enterprise(DOT11_AUTH_ALGORITHM auth) {
  return auth == DOT11_AUTH_ALGO_WPA || auth == DOT11_AUTH_ALGO_RSNA || auth == DOT11_AUTH_ALGO_WPA3 || auth == DOT11_AUTH_ALGO_WPA3_ENT;
}

struct Nearby {
  std::string ssid;
  int signal = 0;
  bool secured = false, connected = false;
  std::wstring profile;
  DOT11_AUTH_ALGORITHM auth = DOT11_AUTH_ALGO_80211_OPEN;
  DOT11_CIPHER_ALGORITHM cipher = DOT11_CIPHER_ALGO_NONE;
};

std::vector<Nearby> nearby(Wifi& wifi, DWORD* error = nullptr) {
  std::vector<Nearby> out;
  PWLAN_AVAILABLE_NETWORK_LIST list = nullptr;
  const DWORD result = WlanGetAvailableNetworkList(wifi.wlan, &wifi.guid, 0, nullptr, &list);
  if (error) *error = result;
  if (result != ERROR_SUCCESS) return out;
  for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
    const auto& entry = list->Network[i];
    const std::string ssid = ssidText(entry.dot11Ssid);
    if (ssid.empty()) continue;
    auto at = std::find_if(out.begin(), out.end(), [&](const Nearby& n) { return n.ssid == ssid; });
    if (at == out.end()) at = out.insert(out.end(), Nearby{ssid});
    at->signal = std::max(at->signal, int(entry.wlanSignalQuality));
    at->connected |= (entry.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
    if (entry.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) at->profile = entry.strProfileName;
    at->secured = entry.bSecurityEnabled;
    at->auth = entry.dot11DefaultAuthAlgorithm;
    at->cipher = entry.dot11DefaultCipherAlgorithm;
  }
  WlanFreeMemory(list);
  std::stable_sort(out.begin(), out.end(), [](const Nearby& a, const Nearby& b) { return a.connected != b.connected ? a.connected : a.signal > b.signal; });
  return out;
}

const char* kNoWifi = "no Wi-Fi interface found";

std::string deniedOr(DWORD code) {
  // Since Windows 11 24H2 the networks around tell where the machine is.
  if (code == ERROR_ACCESS_DENIED) return "Windows lets nobody see Wi-Fi networks until Settings > Privacy & security > Location is on for desktop apps";
  return windowsError(code);
}

// ---------------------------------------------------------------- the band

// Windows has no setting for it, save one of the driver's for administrators. A connection
// can name its access points, though, which holds until Windows joins the network anew. The
// choice counts only as long as it is true.
std::string chosenBand(const Wifi& wifi, const std::wstring& data) {
  FILE* file = _wfopen((data + L"\\wifi-band").c_str(), L"rb");
  if (!file) return "auto";
  char text[256] = {};
  std::fread(text, 1, sizeof text - 1, file);
  std::fclose(file);
  const std::string band = bandOf(wifi.mhz);
  return !band.empty() && text == band + "\t" + wifi.ssid ? band : "auto";
}

void keepBand(const Wifi& wifi, const std::wstring& data, const std::string& band) {
  const std::wstring path = data + L"\\wifi-band";
  if (band == "auto") {
    DeleteFileW(path.c_str());
    return;
  }
  if (FILE* file = _wfopen(path.c_str(), L"wb")) {
    std::fputs((band + "\t" + wifi.ssid).c_str(), file);
    std::fclose(file);
  }
}

int setBand(Wifi& wifi, const std::wstring& data, const std::string& band) {
  if (band != "auto" && band != "2.4" && band != "5" && band != "6") return fail("Usage: omarchy-network-band [auto|2.4|5|6]");
  if (!wifi.connected()) return fail("Error: no connected Wi-Fi device.");
  if (band == "auto") {
    keepBand(wifi, data, band);
    return 0;
  }
  if (bandOf(wifi.mhz) == band) {
    keepBand(wifi, data, band);
    return 0;
  }
  std::vector<const WLAN_BSS_ENTRY*> points;
  for (const auto& point : wifi.points)
    if (ssidText(point.dot11Ssid) == wifi.ssid && bandOf(int(point.ulChCenterFrequency / 1000)) == band) points.push_back(&point);
  if (points.empty()) return fail("Error: " + band + "GHz is not available on this network.");
  std::sort(points.begin(), points.end(), [](const auto* a, const auto* b) { return a->lRssi > b->lRssi; });
  std::vector<BYTE> buffer(sizeof(DOT11_BSSID_LIST) + points.size() * sizeof(DOT11_MAC_ADDRESS));
  auto* list = reinterpret_cast<PDOT11_BSSID_LIST>(buffer.data());
  list->Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
  list->Header.Revision = DOT11_BSSID_LIST_REVISION_1;
  list->Header.Size = sizeof(DOT11_BSSID_LIST);
  list->uNumOfEntries = list->uTotalNumOfEntries = ULONG(points.size());
  for (size_t i = 0; i < points.size(); i++) std::copy_n(points[i]->dot11Bssid, 6, list->BSSIDs[i]);
  const std::string why = connect(wifi, wifi.profile, list);
  if (why.empty()) {
    keepBand(wifi, data, band);
    wifi.mhz = band == "2.4" ? 2437 : band == "5" ? 5180 : 5955;
    return 0;
  }
  connect(wifi, wifi.profile);
  return fail("Error: could not connect on " + band + "; back to the band before. " + why);
}

int printBand(Wifi& wifi, const std::wstring& data) {
  if (!wifi.connected() || wifi.ssid.empty()) return 0;
  print("band\t" + bandOf(wifi.mhz) + "\navailable\t" + join(wifi.bands[wifi.ssid], " ") + "\nselected\t" + chosenBand(wifi, data) + "\n");
  return 0;
}

// ---------------------------------------------------------------- status

std::vector<std::string> dnsInUse(const NET_LUID& luid) {
  std::vector<std::string> out;
  std::vector<BYTE> buffer(32 * 1024);
  ULONG size = ULONG(buffer.size());
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
  ULONG result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  if (result == ERROR_BUFFER_OVERFLOW) {
    buffer.resize(size);
    result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  }
  if (result != NO_ERROR) return out;
  for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next)
    if (a->Luid.Value == luid.Value)
      for (auto* dns = a->FirstDnsServerAddress; dns; dns = dns->Next) out.push_back(address(*reinterpret_cast<const SOCKADDR_INET*>(dns->Address.lpSockaddr)));
  return out;
}

int networkStatus(bool verbose) {
  const Route route = internetRoute();
  Wifi wifi;
  const bool wireless = route.ok && route.adapter.Type == IF_TYPE_IEEE80211 && open(wifi) && wifi.connected();
  if (wireless) readPoints(wifi);
  if (!verbose) {
    if (!route.ok) print("disconnected\t\t\t\n");
    else if (!wireless) print("ethernet\t" + utf8(route.adapter.Alias) + "\t\t\n");
    else print("wifi\t" + (wifi.ssid.empty() ? wifi.name : wifi.ssid) + "\t" + std::to_string(wifi.signal) + "\t" + std::to_string(wifi.mhz) + "\n");
    return 0;
  }
  if (!route.ok) return 0;
  std::string out = "iface\t" + utf8(route.adapter.Alias) + "\nip\t" + route.ip + "\nprefix\t" + (route.prefix < 0 ? "" : std::to_string(route.prefix)) + "\ngateway\t" + route.gateway +
                    "\nrx_bytes\t" + std::to_string(route.adapter.InOctets) + "\ntx_bytes\t" + std::to_string(route.adapter.OutOctets) + "\n";
  if (wireless) {
    char rate[32];
    std::snprintf(rate, sizeof rate, "%.1f", wifi.sendMbps);
    // As iw writes a name: a backslash starts a code.
    std::string ssid;
    for (const char c : wifi.ssid) ssid += c == '\\' ? std::string("\\x5c") : c == '\n' || c == '\t' || c == '\r' ? std::string("?") : std::string(1, c);
    out += "type\twifi\nssid\t" + ssid + "\nsignal_dbm\t" + (wifi.dbm ? std::to_string(wifi.dbm) : "") + "\nfreq\t" + (wifi.mhz ? std::to_string(wifi.mhz) : "") + "\nbitrate\t" + rate + " MBit/s\n";
  } else {
    out += "type\tethernet\nspeed\t" + std::to_string(route.adapter.ReceiveLinkSpeed / 1000000) + "\n";
  }
  std::string router, internet;
  IN_ADDR probe{};
  inet_pton(AF_INET, kProbe, &probe);
  std::thread first([&] { if (route.gatewayAddress.s_addr) router = ping(route.gatewayAddress); });
  internet = ping(probe);
  first.join();
  if (!route.gateway.empty()) out += "router_ping_ms\t" + router + "\n";
  print(out + "internet_ping_ms\t" + internet + "\n");
  return 0;
}

int wifiStatus(const std::wstring& data, bool asJson) {
  Wifi wifi;
  if (!open(wifi)) {
    print(asJson ? "{\"radio\": \"off\", \"available\": false, \"connected\": false, \"state\": \"unavailable\"}\n" : "Wi-Fi:       unavailable (no Wi-Fi interface found)\n");
    return 0;
  }
  readPoints(wifi);
  const bool on = radio(wifi) != 0;
  const std::string state = !on ? "disabled" : wifi.connected() ? "connected" : "disconnected", band = bandOf(wifi.mhz), selected = chosenBand(wifi, data);
  Route route;
  std::vector<std::string> dns;
  if (wifi.connected()) {
    route = internetRoute(&wifi.luid);
    dns = dnsInUse(wifi.luid);
  }
  char rate[32] = "";
  if (wifi.sendMbps > 0) std::snprintf(rate, sizeof rate, "%.1f MBit/s", wifi.sendMbps);
  if (asJson) {
    const auto number = [](int value, bool known) { return known ? std::to_string(value) : std::string("null"); };
    print("{\"radio\": " + json(on ? "on" : "off") + ", \"available\": true, \"connected\": " + (wifi.connected() ? "true" : "false") + ", \"state\": " + json(state) + ", \"device\": " +
          json(wifi.name) + ", \"ssid\": " + json(wifi.ssid) + ", \"connection\": " + json(utf8(wifi.profile)) + ", \"signal\": " + number(wifi.signal, wifi.connected()) + ", \"signal_dbm\": " +
          number(wifi.dbm, wifi.dbm != 0) + ", \"freq_mhz\": " + number(wifi.mhz, wifi.mhz != 0) + ", \"band\": " + json(band) + ", \"band_selected\": " + json(selected) + ", \"band_available\": " +
          jsonList(wifi.connected() ? wifi.bands[wifi.ssid] : std::vector<std::string>()) + ", \"bitrate\": " + json(rate) + ", \"ip\": " + json(route.ip) + ", \"prefix\": " + number(route.prefix, route.prefix >= 0) +
          ", \"gateway\": " + json(route.gateway) + ", \"dns\": " + jsonList(dns) + "}\n");
    return 0;
  }
  std::string out = "Radio:       " + std::string(on ? "on" : "off") + "\nInterface:   " + wifi.name + "\nState:       " + state + "\n";
  if (wifi.connected()) {
    out += "SSID:        " + wifi.ssid + "\nSignal:      " + std::to_string(wifi.signal) + "%" + (wifi.dbm ? " / " + std::to_string(wifi.dbm) + " dBm" : "") + "\n";
    if (!band.empty()) out += "Band:        " + band + " GHz (" + std::to_string(wifi.mhz) + " MHz)" + (selected == "auto" ? "" : " [pinned " + selected + " GHz]") + "\n";
    if (*rate) out += "Bitrate:     " + std::string(rate) + "\n";
    if (!route.ip.empty()) out += "IPv4:        " + route.ip + "/" + std::to_string(route.prefix) + "\n";
    if (!route.gateway.empty()) out += "Gateway:     " + route.gateway + "\n";
    if (!dns.empty()) out += "DNS:         " + join(dns, ", ") + "\n";
  }
  print(out);
  return 0;
}

int listNetworks(Wifi& wifi, bool asJson) {
  DWORD error = 0;
  const auto networks = nearby(wifi, &error);
  if (error != ERROR_SUCCESS) return fail("Error: " + deniedOr(error));
  readPoints(wifi);
  if (networks.empty()) print(asJson ? "[]\n" : "No Wi-Fi networks found.\n");
  if (networks.empty()) return 0;
  std::string out;
  if (!asJson) out = "   SSID                             SIGNAL  BANDS        SECURITY          STATUS\n";
  std::vector<std::string> rows;
  for (const auto& n : networks) {
    const auto& bands = wifi.bands[n.ssid];
    const std::string security = securityName(n.auth, n.secured);
    if (asJson) {
      rows.push_back("{\"ssid\": " + json(n.ssid) + ", \"signal\": " + std::to_string(n.signal) + ", \"security\": " + json(security) + ", \"bands\": " + jsonList(bands) + ", \"connected\": " +
                     (n.connected ? "true" : "false") + ", \"known\": " + (n.profile.empty() ? "false" : "true") + "}");
      continue;
    }
    char row[256];
    std::snprintf(row, sizeof row, "%-2s %-32s %5d%%  %-11s  %-16s  %s\n", n.connected ? "*" : "", n.ssid.c_str(), n.signal, join(bands, "/").c_str(), security.c_str(),
                  n.connected ? "connected" : n.profile.empty() ? "" : "known");
    out += row;
  }
  print(asJson ? "[" + join(rows, ", ") + "]\n" : out);
  return 0;
}

int listSaved(Wifi& wifi, bool asJson) {
  const auto saved = savedNetworks(wifi);
  std::vector<std::string> rows;
  std::string out;
  for (const auto& s : saved) {
    const bool active = wifi.connected() && s.name == wifi.profile;
    rows.push_back("{\"name\": " + json(utf8(s.name)) + ", \"ssid\": " + json(s.ssid) + ", \"active\": " + (active ? "true" : "false") + ", \"autoconnect\": " + (s.automatic ? "true" : "false") + "}");
    out += std::string(active ? "*  " : "   ") + s.ssid + (s.automatic ? "" : "  (not by itself)") + "\n";
  }
  print(asJson ? "[" + join(rows, ", ") + "]\n" : saved.empty() ? "No saved Wi-Fi profiles.\n" : out);
  return 0;
}

// ---------------------------------------------------------------- connecting

std::wstring newProfile(const std::string& ssid, const Nearby& network, const std::string& password, bool hidden) {
  std::wstring hex, auth, cipher = L"AES";
  for (const char c : ssid) {
    wchar_t two[3];
    swprintf(two, 3, L"%02X", uint8_t(c));
    hex += two;
  }
  bool wep = false;
  switch (network.auth) {
  case DOT11_AUTH_ALGO_WPA_PSK: auth = L"WPAPSK"; break;
  case DOT11_AUTH_ALGO_WPA3_SAE: auth = L"WPA3SAE"; break;
  case DOT11_AUTH_ALGO_OWE: auth = L"OWE"; break;
  case DOT11_AUTH_ALGO_80211_OPEN:
  case DOT11_AUTH_ALGO_80211_SHARED_KEY:
    auth = network.auth == DOT11_AUTH_ALGO_80211_OPEN ? L"open" : L"shared";
    wep = network.secured;
    cipher = wep ? L"WEP" : L"none";
    break;
  default: auth = L"WPA2PSK";
  }
  if (network.cipher == DOT11_CIPHER_ALGO_TKIP) cipher = L"TKIP";
  const std::wstring name = xmlEscape(wide(ssid));
  std::wstring xml = L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + name + L"</name><SSIDConfig><SSID><hex>" + hex + L"</hex><name>" + name +
                     L"</name></SSID>" + (hidden ? L"<nonBroadcast>true</nonBroadcast>" : L"") + L"</SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode><MSM><security><authEncryption><authentication>" +
                     auth + L"</authentication><encryption>" + cipher + L"</encryption><useOneX>false</useOneX></authEncryption>";
  if (!password.empty()) {
    const bool raw = wep || (password.size() == 64 && password.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos);
    xml += std::wstring(L"<sharedKey><keyType>") + (raw ? L"networkKey" : L"passPhrase") + L"</keyType><protected>false</protected><keyMaterial>" + xmlEscape(wide(password)) + L"</keyMaterial></sharedKey>";
    if (wep) xml += L"<keyIndex>0</keyIndex>";
  }
  return xml + L"</security></MSM></WLANProfile>";
}

std::string readLine() {
  std::string line;
  for (int c; (c = std::getchar()) != EOF && c != '\n';) if (c != '\r') line += char(c);
  return line;
}

int connectTo(const std::wstring& data, const Strings& args, bool asJson) {
  std::string ssid, password;
  bool given = false, hidden = false, options = true, identity = false;
  for (size_t i = 0; i < args.size(); i++) {
    const std::wstring& arg = args[i];
    if (options && arg == L"--") options = false;
    else if (options && arg == L"--password-stdin") password = readLine(), given = true;
    else if (options && arg == L"--password" && i + 1 < args.size()) password = utf8(args[++i]), given = true;
    else if (options && arg == L"--identity" && i + 1 < args.size()) identity = true, i++;
    else if (options && arg == L"--interface" && i + 1 < args.size()) i++; // the one there is
    else if (options && arg == L"--hidden") hidden = true;
    else if (options && arg.starts_with(L"--")) return fail("Error: unknown option '" + utf8(arg) + "'", 2);
    else if (ssid.empty()) ssid = utf8(arg);
    else return fail("Error: unexpected argument '" + utf8(arg) + "'", 2);
  }
  if (ssid.empty()) return fail("Usage: omarchy network wifi connect <ssid> [--password-stdin] [--hidden]", 2);
  Wifi wifi;
  if (!open(wifi)) return fail(std::string("Error: ") + kNoWifi);
  Nearby network{ssid, 0, true, false, {}, DOT11_AUTH_ALGO_RSNA_PSK, DOT11_CIPHER_ALGO_CCMP};
  bool seen = false;
  for (const auto& n : nearby(wifi)) if (n.ssid == ssid) network = n, seen = true;
  if (!seen && !hidden) {
    scan(wifi);
    for (const auto& n : nearby(wifi)) if (n.ssid == ssid) network = n, seen = true;
  }
  for (const auto& s : savedNetworks(wifi)) if (s.ssid == ssid && network.profile.empty()) network.profile = s.name;
  if (network.profile.empty() && !seen && !hidden) return fail("Error: network '" + ssid + "' not found");

  std::string why;
  if (network.profile.empty() || given) {
    if (identity || enterprise(network.auth)) {
      ShellExecuteW(nullptr, L"open", L"ms-settings:network-wifi", nullptr, nullptr, SW_SHOWNORMAL);
      return fail("Error: Windows itself signs in to enterprise networks. Its Wi-Fi settings are open.");
    }
    if (network.secured && network.auth != DOT11_AUTH_ALGO_OWE && password.empty()) return fail("Secrets were required: network '" + ssid + "' needs a password (--password-stdin)", 2);
    if (network.auth != DOT11_AUTH_ALGO_80211_OPEN && network.auth != DOT11_AUTH_ALGO_OWE && (password.size() < 8 || password.size() > 64)) return fail("Error: Wi-Fi passphrase must be 8-63 characters (or 64 hex characters)", 2);
    const std::wstring before = network.profile.empty() ? std::wstring() : profileXml(wifi, network.profile);
    const std::wstring name = network.profile.empty() ? wide(ssid) : network.profile;
    DWORD reason = 0;
    std::wstring xml = newProfile(ssid, network, password, hidden);
    if (name != wide(ssid)) xml.replace(xml.find(L"<name>") + 6, xmlEscape(wide(ssid)).size(), xmlEscape(name));
    DWORD result = WlanSetProfile(wifi.wlan, &wifi.guid, 0, xml.c_str(), nullptr, TRUE, nullptr, &reason);
    if (result == ERROR_ACCESS_DENIED) result = WlanSetProfile(wifi.wlan, &wifi.guid, WLAN_PROFILE_USER, xml.c_str(), nullptr, TRUE, nullptr, &reason);
    if (result != ERROR_SUCCESS) return fail("Error: Windows did not take the network: " + windowsError(result));
    why = connect(wifi, name);
    if (!why.empty()) { // as it was
      if (before.empty()) WlanDeleteProfile(wifi.wlan, &wifi.guid, name.c_str(), nullptr);
      else WlanSetProfile(wifi.wlan, &wifi.guid, 0, before.c_str(), nullptr, TRUE, nullptr, &reason);
    }
  } else why = connect(wifi, network.profile);
  if (!why.empty()) return fail("Error: " + why);
  return asJson ? wifiStatus(data, true) : 0;
}

int forget(const Strings& args, bool asJson) {
  std::string target;
  for (const auto& arg : args) if (arg != L"--ssid" && arg != L"--") target = utf8(arg);
  if (target.empty()) return fail("Usage: omarchy network wifi forget [--ssid] <ssid>", 2);
  Wifi wifi;
  if (!open(wifi)) return fail(std::string("Error: ") + kNoWifi);
  std::vector<std::string> gone;
  for (const auto& s : savedNetworks(wifi)) {
    if (s.ssid != target) continue;
    if (const DWORD result = WlanDeleteProfile(wifi.wlan, &wifi.guid, s.name.c_str(), nullptr); result != ERROR_SUCCESS)
      return fail("Error: " + (result == ERROR_ACCESS_DENIED ? "this network belongs to the whole machine: an administrator can forget it" : windowsError(result)));
    gone.push_back("{\"name\": " + json(utf8(s.name)) + ", \"ssid\": " + json(s.ssid) + "}");
  }
  if (gone.empty()) return fail("Error: no saved Wi-Fi profile matching '" + target + "'");
  if (asJson) print("{\"forgotten\": [" + join(gone, ", ") + "]}\n");
  return 0;
}

// ---------------------------------------------------------------- the password

// Empty with the reason in `why`; a network without one has no reason either.
std::string wifiPassword(Wifi& wifi, std::string& why) {
  if (enterprise(wifi.auth)) return why = "Enterprise Wi-Fi has no shareable password", std::string();
  const std::wstring xml = profileXml(wifi, wifi.profile, true);
  if (xml.empty()) return why = "Could not read the Wi-Fi password", std::string();
  const std::wstring key = xmlValue(xml, L"keyMaterial");
  if (key.empty()) return {};
  if (xmlValue(xml, L"protected") == L"true") return why = "Windows shows this password in Settings > Network & internet > Wi-Fi, or to an administrator", std::string();
  return utf8(key);
}

int password() {
  Wifi wifi;
  if (!open(wifi) || !wifi.connected()) return fail("No active Wi-Fi connection");
  std::string why;
  const std::string key = wifiPassword(wifi, why);
  if (key.empty()) return fail(why.empty() ? "This network has no password" : why);
  print(key + "\n");
  return 0;
}

void printCode(const std::vector<std::vector<bool>>& code) {
  const std::string empty(code.size() + 8, '0');
  std::string out;
  for (int i = 0; i < 4; i++) out += empty + "\n";
  for (const auto& row : code) {
    out += "0000";
    for (const bool dark : row) out += dark ? '1' : '0';
    out += "0000\n";
  }
  for (int i = 0; i < 4; i++) out += empty + "\n";
  print(out);
}

int qr(const Strings& args) {
  // For tests: any text, without a word about the network.
  if (args.size() == 3 && args[0] == L"--text") {
    printCode(qrCode(utf8(args[1]), _wtoi(args[2].c_str())));
    return 0;
  }
  Wifi wifi;
  if (!open(wifi) || !wifi.connected()) return fail("No active Wi-Fi connection");
  if (enterprise(wifi.auth)) return fail("Enterprise Wi-Fi cannot be shared with a password QR code");
  std::string why;
  const std::string key = wifiPassword(wifi, why);
  if (key.empty() && (!why.empty() || (wifi.secured && wifi.auth != DOT11_AUTH_ALGO_OWE))) return fail(why.empty() ? "Could not read the Wi-Fi password" : why);
  const auto escape = [](const std::string& text) {
    std::string out;
    for (const char c : text) (strchr("\\;,:\"", c) && c ? out += '\\' : out) += c;
    return out;
  };
  const std::string security = key.empty() ? "nopass" : wifi.auth == DOT11_AUTH_ALGO_80211_OPEN || wifi.auth == DOT11_AUTH_ALGO_80211_SHARED_KEY ? "WEP" : "WPA";
  const bool hidden = xmlValue(profileXml(wifi, wifi.profile), L"nonBroadcast") == L"true";
  const auto code = qrCode("WIFI:T:" + security + ";S:" + escape(wifi.ssid) + ";P:" + escape(key) + ";" + (hidden ? "H:true;" : "") + ";");
  if (code.empty()) return fail("The network's name and password are too long for the code");
  // The panel takes plain names only, and hands this one back for the password.
  if (std::find(args.begin(), args.end(), L"--meta") != args.end()) print("meta\twifi\t" + security + "\t" + wifi.ssid + "\n");
  printCode(code);
  return 0;
}

// ---------------------------------------------------------------- the rest of Wi-Fi

int wifiCommand(Strings args, const std::wstring& data) {
  bool asJson = false;
  for (size_t i = 0; i < args.size() && args[i] != L"--";) {
    if (args[i] == L"--json") asJson = true, args.erase(args.begin() + ptrdiff_t(i));
    else i++;
  }
  const char* usage = "Usage: omarchy network wifi [--json] status | on | off | toggle | list [--rescan|--known] | scan |\n"
                      "       connect <ssid> [--password-stdin|--password <secret>] [--hidden] | disconnect | forget <ssid> |\n"
                      "       password | band [auto|2.4|5|6]\n";
  const std::wstring command = args.empty() ? L"" : args[0];
  if (!args.empty()) args.erase(args.begin());
  if (command.empty() || command == L"--help" || command == L"-h") {
    std::fputs(usage, command.empty() ? stderr : stdout);
    return command.empty() ? 2 : 0;
  }
  if (command == L"status") return wifiStatus(data, asJson);
  if (command == L"connect") return connectTo(data, args, asJson);
  if (command == L"forget") return forget(args, asJson);
  if (command == L"password") return password();
  Wifi wifi;
  if (!open(wifi)) return fail(std::string("Error: ") + kNoWifi);
  if (command == L"on" || command == L"off" || command == L"toggle") {
    const bool on = command == L"toggle" ? radio(wifi) == 0 : command == L"on";
    if (const DWORD result = setRadio(wifi, on); result != ERROR_SUCCESS) return fail("Error: " + windowsError(result));
    return asJson ? wifiStatus(data, true) : 0;
  }
  if (command == L"list" || command == L"scan") {
    if (std::find(args.begin(), args.end(), L"--known") != args.end()) return listSaved(wifi, asJson);
    if (command == L"scan" || std::find(args.begin(), args.end(), L"--rescan") != args.end()) scan(wifi);
    return listNetworks(wifi, asJson);
  }
  if (command == L"disconnect") {
    if (const DWORD result = WlanDisconnect(wifi.wlan, &wifi.guid, nullptr); result != ERROR_SUCCESS) return fail("Error: " + windowsError(result));
    return 0;
  }
  if (command == L"band") {
    readPoints(wifi);
    if (!args.empty()) return setBand(wifi, data, utf8(args[0]));
    if (!wifi.connected()) return print("No active Wi-Fi connection.\n"), 0;
    const std::string band = bandOf(wifi.mhz), selected = chosenBand(wifi, data);
    if (asJson) print("{\"current\": " + json(band) + ", \"selected\": " + json(selected) + ", \"available\": " + jsonList(wifi.bands[wifi.ssid]) + "}\n");
    else print("Band:        " + (band.empty() ? "unknown" : band + " GHz") + "\nSelected:    " + selected + "\nAvailable:   " + join(wifi.bands[wifi.ssid], ", ") + "\n");
    return 0;
  }
  std::fputs(usage, stderr);
  return 2;
}

int ethernet(const Strings& args) {
  const bool asJson = std::find(args.begin(), args.end(), L"--json") != args.end();
  for (const auto& arg : args)
    if (arg != L"--json" && arg != L"status") return fail("Windows Settings > Network & internet > Ethernet sets the address of a wired network. Here: omarchy network ethernet status", 127);
  std::vector<std::string> rows;
  std::string out;
  for (const auto& row : hardwareAdapters()) {
    if (row.Type != IF_TYPE_ETHERNET_CSMACD) continue;
    const bool up = row.OperStatus == IfOperStatusUp;
    const Route route = up ? internetRoute(&row.InterfaceLuid) : Route();
    const std::string speed = up ? std::to_string(row.ReceiveLinkSpeed / 1000000) : "";
    rows.push_back("{\"device\": " + json(utf8(row.Alias)) + ", \"connected\": " + (up ? "true" : "false") + ", \"speed\": " + (up ? speed : "null") + ", \"ip\": " + json(route.ip) + ", \"gateway\": " + json(route.gateway) + "}");
    out += utf8(row.Alias) + ": " + (up ? "connected, " + speed + " Mbps" + (route.ip.empty() ? "" : ", " + route.ip) : "not connected") + "\n";
  }
  print(asJson ? "[" + join(rows, ", ") + "]\n" : out.empty() ? "No wired network here.\n" : out);
  return 0;
}

// ---------------------------------------------------------------- DNS

struct Provider {
  const char* name;
  const wchar_t *v4, *v6;
};
constexpr Provider kProviders[] = {
    {"Cloudflare", L"1.1.1.1,1.0.0.1", L"2606:4700:4700::1111,2606:4700:4700::1001"},
    {"Google", L"8.8.8.8,8.8.4.4", L"2001:4860:4860::8888,2001:4860:4860::8844"},
    {"AliDNS", L"223.5.5.5,223.6.6.6", L"2400:3200::1,2400:3200:baba::1"},
    {"DHCP", L"", L""}, // the network's own
};

bool elevated() {
  HANDLE token = nullptr;
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  GetTokenInformation(token, TokenElevation, &elevation, sizeof elevation, &size);
  CloseHandle(token);
  return elevation.TokenIsElevated;
}

// Addresses only: this ends up in an administrator's hands.
bool splitServers(const std::wstring& text, std::wstring& v4, std::wstring& v6) {
  size_t at = 0;
  while ((at = text.find_first_not_of(L" ,\t\r\n", at)) != std::wstring::npos) {
    const size_t end = std::min(text.find_first_of(L" ,\t\r\n", at), text.size());
    const std::wstring server = text.substr(at, end - at);
    IN_ADDR a4;
    IN6_ADDR a6;
    std::wstring* list = InetPtonW(AF_INET, server.c_str(), &a4) == 1 ? &v4 : InetPtonW(AF_INET6, server.c_str(), &a6) == 1 ? &v6 : nullptr;
    if (!list) return false;
    *list += (list->empty() ? L"" : L",") + server;
    at = end;
  }
  return !v4.empty() || !v6.empty();
}

int dns(const Strings& args) {
  if (args.empty()) return print(std::string(dnsProvider()) + "\n"), 0;
  std::wstring v4, v6, wanted = args[0];
  bool found = false;
  for (const auto& p : kProviders)
    if (!_wcsicmp(wanted.c_str(), wide(p.name).c_str())) v4 = p.v4, v6 = p.v6, found = true;
  if (!found && !_wcsicmp(wanted.c_str(), L"Custom")) {
    std::wstring servers;
    for (size_t i = 1; i < args.size(); i++) servers += args[i] + L" ";
    if (servers.empty()) {
      print("Configuring custom DNS servers...\n\nEnter your DNS servers (space-separated, e.g. '192.168.1.1 1.1.1.1'):\n");
      servers = wide(readLine());
    }
    if (!splitServers(servers, v4, v6)) return fail(servers.empty() ? "Error: No DNS servers provided." : "Error: these are not addresses of DNS servers.");
    wanted = L"Custom " + v4 + (v4.empty() || v6.empty() ? L"" : L",") + v6;
    found = true;
  }
  if (!found) return fail("Usage: omarchy-dns [Cloudflare|Google|AliDNS|DHCP|Custom [servers]]");

  if (!elevated()) { // Windows asks, as Omarchy does for the password
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), DWORD(self.size())));
    const std::wstring parameters = L"--own omarchy-dns " + wanted;
    SHELLEXECUTEINFOW run{sizeof run};
    run.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    run.lpVerb = L"runas";
    run.lpFile = self.c_str();
    run.lpParameters = parameters.c_str();
    run.nShow = SW_HIDE;
    if (!ShellExecuteExW(&run)) return fail(GetLastError() == ERROR_CANCELLED ? "The DNS servers stay as they are." : "Error: " + windowsError(GetLastError()));
    WaitForSingleObject(run.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(run.hProcess, &code);
    CloseHandle(run.hProcess);
    return code ? fail("Error: Windows did not take the DNS servers.") : 0;
  }
  DWORD result = NO_ERROR;
  int count = 0;
  for (const auto& row : hardwareAdapters())
    for (const bool six : {false, true}) {
      DNS_INTERFACE_SETTINGS settings{};
      settings.Version = DNS_INTERFACE_SETTINGS_VERSION1;
      settings.Flags = DNS_SETTING_NAMESERVER | (six ? DNS_SETTING_IPV6 : 0);
      settings.NameServer = (six ? v6 : v4).data();
      const DWORD r = SetInterfaceDnsSettings(row.InterfaceGuid, &settings);
      if (r == NO_ERROR) count++;
      else if (!six && row.OperStatus == IfOperStatusUp) result = r; // IPv6 may be off
    }
  if (result != NO_ERROR || !count) return fail("Error: " + windowsError(result));
  if (const HMODULE api = LoadLibraryExW(L"dnsapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
    if (const auto flush = reinterpret_cast<BOOL(WINAPI*)()>(GetProcAddress(api, "DnsFlushResolverCache"))) flush();
  return 0;
}

} // namespace

int run(const Strings& command, const std::wstring& data) {
  _setmode(_fileno(stdout), _O_BINARY); // bash and the panels take \n
  const std::string name = command.empty() ? "" : utf8(command[0]);
  const Strings args(command.begin() + (command.empty() ? 0 : 1), command.end());
  if (name == "omarchy-network-status") {
    if (args.size() > 1 || (args.size() == 1 && args[0] != L"--verbose")) return fail("Usage: omarchy-network-status [--verbose]", 2);
    return networkStatus(!args.empty());
  }
  if (name == "omarchy-network-wifi") return wifiCommand(args, data);
  if (name == "omarchy-network-wifi-connected") {
    const Route route = internetRoute();
    return route.ok && route.adapter.Type == IF_TYPE_IEEE80211 ? 0 : 1;
  }
  if (name == "omarchy-network-band") {
    if (args.size() > 1) return fail("Usage: omarchy-network-band [auto|2.4|5|6]");
    Wifi wifi;
    if (!open(wifi)) return args.empty() ? 0 : fail("Error: no connected Wi-Fi device.");
    readPoints(wifi);
    return args.empty() ? printBand(wifi, data) : setBand(wifi, data, utf8(args[0]));
  }
  if (name == "omarchy-network-password") return password();
  if (name == "omarchy-network-qr") return qr(args);
  if (name == "omarchy-network-ethernet") return ethernet(args);
  if (name == "omarchy-restart-wifi") {
    Wifi wifi;
    if (!open(wifi)) return fail(std::string("Error: ") + kNoWifi);
    setRadio(wifi, false);
    Sleep(1000);
    const DWORD result = setRadio(wifi, true);
    return result == ERROR_SUCCESS ? 0 : fail("Error: " + windowsError(result));
  }
  if (name == "omarchy-network-speedtest") return speedTest(args);
  if (name == "omarchy-disk-speedtest") return diskTest(args);
  if (name == "omarchy-dns") return dns(args);
  return linuxTool(name, args);
}

} // namespace winakase::own
