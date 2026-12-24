#include "networking.h"

#include <QHash>
#include <QRegularExpression>
#include <QMetaObject>
#include <QPointer>

#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <netlistmgr.h>
#include <wlanapi.h>

namespace winakase::qs {
namespace {

Networking* gNetworking = nullptr;

enum Security { Wpa3SuiteB192, Sae, Wpa2Eap, Wpa2Psk, WpaEap, WpaPsk, StaticWep, DynamicWep, Leap, Owe, Open, Unknown };

int securityOf(DOT11_AUTH_ALGORITHM auth, bool encrypted) {
  switch (int(auth)) {
  case DOT11_AUTH_ALGO_80211_OPEN: return encrypted ? StaticWep : Open;
  case DOT11_AUTH_ALGO_80211_SHARED_KEY: return StaticWep;
  case DOT11_AUTH_ALGO_WPA: return WpaEap;
  case DOT11_AUTH_ALGO_WPA_PSK: return WpaPsk;
  case DOT11_AUTH_ALGO_RSNA: return Wpa2Eap;
  case DOT11_AUTH_ALGO_RSNA_PSK: return Wpa2Psk;
  case 8: return Wpa3SuiteB192; // WPA3 (enterprise 192)
  case 9: return Sae;           // WPA3-SAE
  case 10: return Owe;          // OWE
  case 11: return Wpa2Eap;      // WPA3 enterprise
  default: return Unknown;
  }
}

void queueRefresh() {
  if (gNetworking) QMetaObject::invokeMethod(gNetworking, "changedOutside", Qt::QueuedConnection);
}

void WINAPI wlanNotify(PWLAN_NOTIFICATION_DATA, PVOID) { queueRefresh(); }
void WINAPI ipNotify(PVOID, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) { queueRefresh(); }

QString guidString(const GUID& guid) {
  wchar_t text[64];
  StringFromGUID2(guid, text, 64);
  return QString::fromWCharArray(text);
}

bool parseGuid(const QString& text, GUID* guid) {
  return SUCCEEDED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(text.utf16()), guid));
}

bool isVirtual(const QString& description) {
  for (const char* word : {"Hyper-V", "Virtual", "VPN", "Loopback", "TAP-", "WireGuard", "Tailscale", "VMware", "VirtualBox", "Bluetooth"}) {
    if (description.contains(QLatin1String(word), Qt::CaseInsensitive)) return true;
  }
  return false;
}

} // namespace

// ---------------------------------------------------------------- network

void WifiNetwork::connect() {
  auto* net = qobject_cast<NetworkDevice*>(parent());
  GUID guid;
  if (!gNetworking || !net || profile.isEmpty() || !parseGuid(net->guid, &guid)) return;
  const std::wstring p = profile.toStdWString();
  WLAN_CONNECTION_PARAMETERS params{};
  params.wlanConnectionMode = wlan_connection_mode_profile;
  params.strProfile = p.c_str();
  params.dot11BssType = dot11_BSS_type_any;
  WlanConnect(static_cast<HANDLE>(gNetworking->wlan()), &guid, &params, nullptr);
}

void WifiNetwork::disconnect() {
  auto* net = qobject_cast<NetworkDevice*>(parent());
  GUID guid;
  if (gNetworking && net && parseGuid(net->guid, &guid)) WlanDisconnect(static_cast<HANDLE>(gNetworking->wlan()), &guid, nullptr);
}

void WifiNetwork::forget() {
  auto* net = qobject_cast<NetworkDevice*>(parent());
  GUID guid;
  if (!gNetworking || !net || profile.isEmpty() || !parseGuid(net->guid, &guid)) return;
  WlanDeleteProfile(static_cast<HANDLE>(gNetworking->wlan()), &guid, profile.toStdWString().c_str(), nullptr);
}

void NetworkDevice::setScannerEnabled(bool enabled) {
  if (enabled == scanning) return;
  scanning = enabled;
  emit scannerEnabledChanged();
  if (enabled && gNetworking) gNetworking->scan(this);
}

// ---------------------------------------------------------------- networking

Networking::Networking(QObject* parent) : QObject(parent) {
  gNetworking = this;
  mDebounce.setSingleShot(true);
  mDebounce.setInterval(300); // a connect sends a burst of notifications
  QObject::connect(&mDebounce, &QTimer::timeout, this, &Networking::refresh);
  // While the panel shows the list (scannerEnabled), scan now and then as
  // NetworkManager does.
  mScanTimer.setInterval(10000);
  QObject::connect(&mScanTimer, &QTimer::timeout, this, [this] {
    if (mWifi && mWifi->scanning) scan(mWifi);
    else mScanTimer.stop();
  });
}

Networking::~Networking() {
  if (mIpNotify) CancelMibChangeNotify2(mIpNotify);
  if (mWlan) {
    WlanRegisterNotification(static_cast<HANDLE>(mWlan), WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
    WlanCloseHandle(static_cast<HANDLE>(mWlan), nullptr);
  }
  gNetworking = nullptr;
}

void Networking::start() {
  DWORD version = 0;
  HANDLE wlan = nullptr;
  if (WlanOpenHandle(2, nullptr, &version, &wlan) == ERROR_SUCCESS) {
    mWlan = wlan;
    WlanRegisterNotification(wlan, WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM, TRUE, wlanNotify, nullptr, nullptr, nullptr);
  }
  HANDLE notify = nullptr;
  if (NotifyIpInterfaceChange(AF_UNSPEC, ipNotify, nullptr, FALSE, &notify) == NO_ERROR) mIpNotify = notify;
  refresh();
}

void Networking::changedOutside() { mDebounce.start(); }

void Networking::refresh() {
  // Wi-Fi: the first WLAN interface.
  if (mWlan) {
    PWLAN_INTERFACE_INFO_LIST interfaces = nullptr;
    if (WlanEnumInterfaces(static_cast<HANDLE>(mWlan), nullptr, &interfaces) == ERROR_SUCCESS && interfaces->dwNumberOfItems > 0) {
      const WLAN_INTERFACE_INFO& info = interfaces->InterfaceInfo[0];
      if (!mWifi) {
        mWifi = new NetworkDevice(this);
        mWifi->type = 2;
      }
      mWifi->guid = guidString(info.InterfaceGuid);
      refreshWifi(mWifi);
    }
    if (interfaces) WlanFreeMemory(interfaces);
  }
  refreshWired();

  QList<QObject*> values;
  if (mWired) values << mWired;
  if (mWifi) values << mWifi;
  mDevices.setValues(values);
  checkConnectivity();
}

void Networking::refreshWifi(NetworkDevice* device) {
  GUID guid;
  if (!parseGuid(device->guid, &guid)) return;
  const HANDLE wlan = static_cast<HANDLE>(mWlan);

  // Its friendly name ("Wi-Fi"), as netsh and Settings call it.
  NET_LUID luid;
  wchar_t alias[IF_MAX_STRING_SIZE + 1] = {};
  if (ConvertInterfaceGuidToLuid(&guid, &luid) == NO_ERROR && ConvertInterfaceLuidToAlias(&luid, alias, IF_MAX_STRING_SIZE) == NO_ERROR)
    device->name = QString::fromWCharArray(alias);
  // The panels hand it to commands and take Linux's kind of name only; in another language
  // Windows' own is not one. The commands know the interface without it.
  static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.:-]*$"));
  if (!plain.match(device->name).hasMatch()) device->name = QStringLiteral("wifi");

  // Radio: on when a radio is on in software and hardware.
  bool software = false, hardware = false;
  DWORD size = 0;
  PWLAN_RADIO_STATE radio = nullptr;
  if (WlanQueryInterface(wlan, &guid, wlan_intf_opcode_radio_state, nullptr, &size, reinterpret_cast<PVOID*>(&radio), nullptr) == ERROR_SUCCESS && radio) {
    for (DWORD i = 0; i < radio->dwNumberOfPhys; i++) {
      software |= radio->PhyRadioState[i].dot11SoftwareRadioState == dot11_radio_state_on;
      hardware |= radio->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_on;
    }
    WlanFreeMemory(radio);
  }
  const bool enabled = software && hardware;
  if (enabled != mWifiEnabled || hardware != mWifiHardware) {
    mWifiEnabled = enabled;
    mWifiHardware = hardware;
    emit changed();
  }

  PWLAN_AVAILABLE_NETWORK_LIST available = nullptr;
  QHash<QString, WifiNetwork*> old;
  for (auto* n : std::as_const(device->items)) old.insert(n->name, n);
  QList<WifiNetwork*> kept;
  bool connected = false;
  if (WlanGetAvailableNetworkList(wlan, &guid, 0, nullptr, &available) == ERROR_SUCCESS) {
    for (DWORD i = 0; i < available->dwNumberOfItems; i++) {
      const WLAN_AVAILABLE_NETWORK& entry = available->Network[i];
      const QString ssid = QString::fromUtf8(reinterpret_cast<const char*>(entry.dot11Ssid.ucSSID), int(entry.dot11Ssid.uSSIDLength));
      if (ssid.isEmpty()) continue; // hidden
      WifiNetwork* net = nullptr;
      for (auto* k : std::as_const(kept)) if (k->name == ssid) net = k;
      const bool fresh = !net;
      if (!net) net = old.take(ssid);
      if (!net) {
        net = new WifiNetwork(device);
        net->name = ssid;
      }
      // One SSID can come twice (with its saved profile and without): merge.
      if (fresh) {
        net->signalStrength = 0;
        net->connected = false;
        net->known = false;
        net->profile.clear();
        kept << net;
      }
      net->signalStrength = qMax(net->signalStrength, entry.wlanSignalQuality / 100.0);
      net->connected |= (entry.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
      if (entry.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) {
        net->known = true;
        net->profile = QString::fromWCharArray(entry.strProfileName);
      }
      net->security = securityOf(entry.dot11DefaultAuthAlgorithm, entry.bSecurityEnabled);
      connected |= net->connected;
    }
    WlanFreeMemory(available);
  }
  for (auto* gone : std::as_const(old)) gone->deleteLater();
  device->items = kept;
  QList<QObject*> values;
  for (auto* n : std::as_const(kept)) {
    emit n->changed();
    values << n;
  }
  device->list.setValues(values);
  if (device->connected != connected) {
    device->connected = connected;
    emit device->changed();
  }
}

// The physical wired adapter, connected when it is up with a gateway.
void Networking::refreshWired() {
  ULONG size = 16 * 1024;
  QByteArray buffer;
  ULONG result = ERROR_BUFFER_OVERFLOW;
  for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; attempt++) {
    buffer.resize(int(size));
    result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_MULTICAST, nullptr,
                                  reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  }
  if (result != NO_ERROR) return;
  QString name;
  bool connected = false;
  for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next) {
    if (a->IfType != IF_TYPE_ETHERNET_CSMACD || isVirtual(QString::fromWCharArray(a->Description))) continue;
    const bool up = a->OperStatus == IfOperStatusUp && a->FirstGatewayAddress;
    if (name.isEmpty() || (up && !connected)) {
      name = QString::fromWCharArray(a->FriendlyName);
      connected = up;
    }
  }
  if (name.isEmpty()) return;
  if (!mWired) {
    mWired = new NetworkDevice(this);
    mWired->type = 1;
  }
  if (mWired->name != name || mWired->connected != connected) {
    mWired->name = name;
    mWired->connected = connected;
    emit mWired->changed();
  }
}

void Networking::checkConnectivity() {
  INetworkListManager* manager = nullptr;
  int value = 0; // Unknown
  if (SUCCEEDED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&manager)))) {
    NLM_CONNECTIVITY connectivity = NLM_CONNECTIVITY_DISCONNECTED;
    if (SUCCEEDED(manager->GetConnectivity(&connectivity))) {
      if (connectivity & (NLM_CONNECTIVITY_IPV4_INTERNET | NLM_CONNECTIVITY_IPV6_INTERNET)) value = 4;      // Full
      else if (connectivity & (NLM_CONNECTIVITY_IPV4_LOCALNETWORK | NLM_CONNECTIVITY_IPV6_LOCALNETWORK)) value = 3; // Limited
      else value = 1;                                                                                     // None
    }
    manager->Release();
  }
  if (value != mConnectivity) {
    mConnectivity = value;
    emit connectivityChanged();
  }
}

void Networking::setWifiEnabled(bool enabled) {
  GUID guid;
  if (!mWifi || !parseGuid(mWifi->guid, &guid)) return;
  WLAN_PHY_RADIO_STATE state{};
  state.dwPhyIndex = 0;
  state.dot11SoftwareRadioState = enabled ? dot11_radio_state_on : dot11_radio_state_off;
  WlanSetInterface(static_cast<HANDLE>(mWlan), &guid, wlan_intf_opcode_radio_state, sizeof(state), &state, nullptr);
  changedOutside();
}

void Networking::scan(NetworkDevice* device) {
  GUID guid;
  if (!mWlan || !parseGuid(device->guid, &guid)) return;
  WlanScan(static_cast<HANDLE>(mWlan), &guid, nullptr, nullptr, nullptr); // its completion notifies
  if (!mScanTimer.isActive()) mScanTimer.start();
}

} // namespace winakase::qs
