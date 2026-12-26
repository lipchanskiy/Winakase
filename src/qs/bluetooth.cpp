// C++/WinRT first: Qt's keyword macros (signals, slots, emit) must not reach its headers.
#include <winrt/base.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Rfcomm.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <windows.h>

#include <ole2.h>
#include <winioctl.h>
#define COM_NO_WINDOWS_H // or the headers below take our own windows.h

#include <initguid.h>

#include <bluetoothapis.h>
#include <bthdef.h>
#include <bthioctl.h>
#include <cfgmgr32.h>
#include <devicetopology.h>
#include <devpkey.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <mmdeviceapi.h>
#include <shellapi.h>
#include <wrl/client.h>

#include "bluetooth.h"

#include <QCoreApplication>
#include <QPointer>
#include <QRegularExpression>
#include <QUuid>

#include <mutex>
#include <thread>
#include <vector>

namespace winakase::qs {

using namespace winrt::Windows::Devices::Enumeration;
using namespace winrt::Windows::Devices::Radios;
using Microsoft::WRL::ComPtr;

namespace {

Bluetooth* gBluetooth = nullptr;

QString str(const winrt::hstring& s) { return QString::fromWCharArray(s.c_str(), int(s.size())); }

QString hexOf(const QString& address) { return QString(address).remove(QLatin1Char(':')).toUpper(); }

// The battery level headsets, mice and the like report, as Windows' Settings shows it.
constexpr DEVPROPKEY kBattery{{0x104ea319, 0x6ee2, 0x4701, {0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5}}, 2};

QHash<QString, int> batteryLevels() { // by address, "AABBCCDDEEFF"
  QHash<QString, int> levels;
  static const QRegularExpression address(QStringLiteral("([0-9A-F]{12})(?:_C\\d+)?$"));
  for (const wchar_t* bus : {L"BTHENUM", L"BTHLE"}) {
    ULONG size = 0;
    constexpr ULONG which = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    if (CM_Get_Device_ID_List_SizeW(&size, bus, which) != CR_SUCCESS || size < 2) continue;
    std::vector<wchar_t> ids(size);
    if (CM_Get_Device_ID_ListW(bus, ids.data(), size, which) != CR_SUCCESS) continue;
    for (const wchar_t* id = ids.data(); *id; id += wcslen(id) + 1) {
      DEVINST node = 0;
      BYTE level = 0;
      ULONG got = sizeof(level);
      DEVPROPTYPE type = 0;
      const auto m = address.match(QString::fromWCharArray(id).toUpper());
      if (m.hasMatch() && CM_Locate_DevNodeW(&node, const_cast<DEVINSTID_W>(id), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS &&
          CM_Get_DevNode_PropertyW(node, &kBattery, &type, &level, &got, 0) == CR_SUCCESS && type == DEVPROP_TYPE_BYTE && level <= 100)
        levels.insert(m.captured(1), level);
    }
  }
  return levels;
}

// Asks the sound drivers of a headset or speaker to connect it or let it go.
bool audioLink(const QStringList& containers, bool connect) {
  ComPtr<IMMDeviceEnumerator> all;
  ComPtr<IMMDeviceCollection> endpoints;
  UINT count = 0;
  bool asked = false;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) ||
      FAILED(all->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &endpoints)) || FAILED(endpoints->GetCount(&count)))
    return false;
  for (UINT i = 0; i < count; i++) {
    ComPtr<IMMDevice> endpoint, filter;
    ComPtr<IPropertyStore> store;
    ComPtr<IDeviceTopology> topology;
    ComPtr<IConnector> connector;
    ComPtr<IKsControl> control;
    PROPVARIANT container;
    PropVariantInit(&container);
    if (FAILED(endpoints->Item(i, &endpoint)) || FAILED(endpoint->OpenPropertyStore(STGM_READ, &store))) continue;
    const bool ours = SUCCEEDED(store->GetValue(PKEY_Device_ContainerId, &container)) && container.vt == VT_CLSID &&
                      containers.contains(QUuid(*container.puuid).toString(), Qt::CaseInsensitive);
    PropVariantClear(&container);
    if (!ours) continue;
    LPWSTR id = nullptr;
    if (FAILED(endpoint->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, &topology)) || FAILED(topology->GetConnector(0, &connector)) ||
        FAILED(connector->GetDeviceIdConnectedTo(&id)))
      continue;
    const HRESULT found = all->GetDevice(id, &filter);
    CoTaskMemFree(id);
    if (FAILED(found) || FAILED(filter->Activate(__uuidof(IKsControl), CLSCTX_ALL, nullptr, &control))) continue;
    KSPROPERTY property{};
    property.Set = KSPROPSETID_BtAudio;
    property.Id = connect ? KSPROPERTY_ONESHOT_RECONNECT : KSPROPERTY_ONESHOT_DISCONNECT;
    property.Flags = KSPROPERTY_TYPE_GET;
    ULONG got = 0;
    asked |= SUCCEEDED(control->KsProperty(&property, sizeof(property), nullptr, 0, &got));
  }
  return asked;
}

// Ends the link of a classic device.
bool dropLink(const QString& address) {
  BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
  HANDLE radio = nullptr;
  HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
  if (!find) return false;
  BTH_ADDR to = hexOf(address).toULongLong(nullptr, 16);
  DWORD got = 0;
  const bool ok = DeviceIoControl(radio, IOCTL_BTH_DISCONNECT_DEVICE, &to, sizeof(to), nullptr, 0, &got, nullptr);
  CloseHandle(radio);
  BluetoothFindRadioClose(find);
  return ok;
}

void openSettings() { ShellExecuteW(nullptr, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL); }

constexpr auto kClassic = L"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}";
constexpr auto kLowEnergy = L"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}";

} // namespace

// Watches Windows: the radio, the paired devices all the time, others only while scanning,
// as that keeps the radio busy.
struct Bluetooth::Windows {
  explicit Windows(Bluetooth* to) : owner(to) {}
  Bluetooth* owner; // events are posted to it, never touch it from their threads
  Radio radio{nullptr};
  winrt::event_token radioChanged{};
  std::vector<DeviceWatcher> paired, nearby;
  std::thread starter;

  static winrt::hstring selector(const wchar_t* protocol, const wchar_t* more) {
    return winrt::hstring(std::wstring(L"System.Devices.Aep.ProtocolId:=\"") + protocol + L"\"" + more);
  }

  template <typename Map> static BluetoothDevice::Side side(const winrt::hstring& id, const winrt::hstring& name, const Map& properties) {
    BluetoothDevice::Side s;
    s.id = str(id);
    s.name = str(name);
    const auto flag = [&](const wchar_t* key) {
      const auto value = properties.TryLookup(key);
      const auto known = value.template try_as<winrt::Windows::Foundation::IReference<bool>>();
      return known && known.Value();
    };
    s.connected = flag(L"System.Devices.Aep.IsConnected");
    s.paired = flag(L"System.Devices.Aep.IsPaired");
    if (const auto box = properties.TryLookup(L"System.Devices.Aep.ContainerId"))
      if (const auto known = box.template try_as<winrt::Windows::Foundation::IReference<winrt::guid>>()) s.container = QUuid(GUID(known.Value())).toString();
    return s;
  }

  static QString addressIn(const DeviceInformation& device) {
    const auto value = device.Properties().TryLookup(L"System.Devices.Aep.DeviceAddress");
    return value ? str(winrt::unbox_value_or<winrt::hstring>(value, L"")).toUpper() : QString();
  }

  DeviceWatcher watch(const wchar_t* protocol, const wchar_t* more, bool scan) {
    const auto properties = winrt::single_threaded_vector<winrt::hstring>(
        {L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.IsConnected", L"System.Devices.Aep.IsPaired", L"System.Devices.Aep.ContainerId"});
    auto watcher = DeviceInformation::CreateWatcher(selector(protocol, more), properties, DeviceInformationKind::AssociationEndpoint);
    const QString kind = QString::fromWCharArray(protocol);
    auto* to = owner;
    // Windows gives only what changed, so the whole is kept here.
    auto known = std::make_shared<std::pair<std::mutex, std::vector<DeviceInformation>>>();
    const auto tell = [to, kind](const DeviceInformation& d) {
      const QString address = addressIn(d);
      const auto s = side(d.Id(), d.Name(), d.Properties());
      if (!address.isEmpty()) QMetaObject::invokeMethod(to, [to, address, kind, s] { to->seen(address, kind, s); }, Qt::QueuedConnection);
    };
    watcher.Added([known, tell](auto&&, const DeviceInformation& d) {
      std::lock_guard hold(known->first);
      known->second.push_back(d);
      tell(d);
    });
    watcher.Updated([known, tell](auto&&, const DeviceInformationUpdate& u) {
      std::lock_guard hold(known->first);
      for (auto& d : known->second)
        if (d.Id() == u.Id()) {
          d.Update(u);
          tell(d);
        }
    });
    watcher.Removed([known, to, scan](auto&&, const DeviceInformationUpdate& u) {
      const QString id = str(u.Id());
      {
        std::lock_guard hold(known->first);
        std::erase_if(known->second, [&](const DeviceInformation& d) { return d.Id() == u.Id(); });
      }
      QMetaObject::invokeMethod(to, [to, id, scan] { to->gone(id, scan); }, Qt::QueuedConnection);
    });
    watcher.Start();
    return watcher;
  }

  static void end(std::vector<DeviceWatcher>& watchers) {
    for (auto& w : watchers) {
      try {
        w.Stop();
      } catch (const winrt::hresult_error&) { // it had stopped by itself
      }
    }
    watchers.clear();
  }

  void run() {
    winrt::init_apartment();
    try {
      const auto radios = Radio::GetRadiosAsync().get();
      // Its own threads outlive the last thing that uses it, and Windows would take the
      // library away under them as Winakase quits.
      HMODULE kept = nullptr;
      GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"Windows.Devices.Radios.dll", &kept);
      for (const Radio& r : radios)
        if (r.Kind() == RadioKind::Bluetooth) radio = r;
      if (!radio) return; // no Bluetooth here: the panel isn't shown
      auto* to = owner;
      const auto tell = [to](const Radio& r) {
        const bool on = r.State() == RadioState::On;
        QMetaObject::invokeMethod(to, [to, on] { to->radio(true, on); }, Qt::QueuedConnection);
      };
      radioChanged = radio.StateChanged([tell](const Radio& r, auto&&) { tell(r); });
      tell(radio);
      for (const wchar_t* protocol : {kClassic, kLowEnergy}) paired.push_back(watch(protocol, L" AND System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#True", false));
    } catch (const winrt::hresult_error& e) {
      qWarning("bluetooth: Windows doesn't say: %s", qPrintable(str(e.message())));
    }
  }
};

Bluetooth::Bluetooth(QObject* parent) : QObject(parent) {
  gBluetooth = this;
  mBatteryTimer.setInterval(60000); // Windows tells of no change
  connect(&mBatteryTimer, &QTimer::timeout, this, &Bluetooth::readBatteries);
}

Bluetooth::~Bluetooth() {
  gBluetooth = nullptr;
  if (!mWindows) return;
  if (mWindows->starter.joinable()) mWindows->starter.join();
  Windows::end(mWindows->nearby);
  Windows::end(mWindows->paired);
  if (mWindows->radio) mWindows->radio.StateChanged(mWindows->radioChanged);
}

Bluetooth* Bluetooth::instance() { return gBluetooth; }

void Bluetooth::start() {
  mWindows = std::make_unique<Windows>(this);
  mWindows->starter = std::thread([w = mWindows.get()] { w->run(); });
}

void Bluetooth::radio(bool present, bool on) {
  if (present != mPresent) {
    mPresent = present;
    mAdapters.setValues(present ? QList<QObject*>{&mAdapter} : QList<QObject*>{});
    emit defaultAdapterChanged();
  }
  if (on == mAdapter.on) return;
  mAdapter.on = on;
  if (!on) scan(false);
  emit mAdapter.enabledChanged();
}

void Bluetooth::seen(const QString& address, const QString& kind, const BluetoothDevice::Side& side) {
  BluetoothDevice* device = nullptr;
  for (BluetoothDevice* d : std::as_const(mItems))
    if (d->address == address) device = d;
  const bool fresh = !device;
  if (fresh) {
    device = new BluetoothDevice(this);
    device->address = address;
  }
  device->sides.insert(kind, side);
  settle(device);
  if (!fresh) return;
  mItems << device;
  mDevices.setValues(QList<QObject*>(mItems.cbegin(), mItems.cend()));
}

void Bluetooth::gone(const QString& id, bool scanEnded) {
  for (qsizetype i = 0; i < mItems.size(); i++) {
    BluetoothDevice* device = mItems[i];
    for (auto side = device->sides.begin(); side != device->sides.end();) {
      // A paired one out of reach leaves the scan, not the list.
      if (side->id == id && !(scanEnded && side->paired)) side = device->sides.erase(side);
      else ++side;
    }
    if (!device->sides.isEmpty()) {
      settle(device);
      continue;
    }
    mItems.removeAt(i--);
    mDevices.setValues(QList<QObject*>(mItems.cbegin(), mItems.cend()));
    device->deleteLater();
  }
}

// What its sides come to.
void Bluetooth::settle(BluetoothDevice* device) {
  QString name;
  bool connected = false, paired = false;
  for (const auto& side : std::as_const(device->sides)) {
    if (name.isEmpty() || side.paired) name = side.name.isEmpty() ? name : side.name;
    connected |= side.connected;
    paired |= side.paired;
  }
  if (name != device->name) {
    device->name = name;
    emit device->nameChanged();
  }
  if (paired != device->isPaired) {
    device->isPaired = paired;
    emit device->pairedChanged();
  }
  const bool was = device->connected();
  // While it is being connected or let go, only the end of that counts.
  if ((device->state == 3 && !connected) || (device->state == 2 && connected)) return;
  if (device->state != int(connected)) {
    device->state = connected;
    emit device->stateChanged();
  }
  if (was != connected) {
    emit device->connectedChanged();
    QTimer::singleShot(3000, this, &Bluetooth::readBatteries);
  }
}

void Bluetooth::readBatteries() {
  bool any = false;
  for (const BluetoothDevice* d : std::as_const(mItems)) any |= d->connected();
  if (any) mBatteryTimer.start();
  else mBatteryTimer.stop();
  const QHash<QString, int> levels = any ? batteryLevels() : QHash<QString, int>();
  for (BluetoothDevice* d : std::as_const(mItems)) {
    const int level = d->connected() ? levels.value(hexOf(d->address), -1) : -1;
    if (level == d->percent) continue;
    d->percent = level;
    emit d->batteryChanged();
  }
}

BluetoothDevice* Bluetooth::find(const QString& which) const {
  for (BluetoothDevice* d : mItems)
    if (hexOf(d->address) == hexOf(QString(which).replace(QLatin1Char('-'), QLatin1Char(':')))) return d;
  for (BluetoothDevice* d : mItems)
    if (!which.isEmpty() && d->name.compare(which, Qt::CaseInsensitive) == 0) return d;
  return nullptr;
}

void Bluetooth::setPower(bool on) {
  if (!mPresent) return;
  std::thread([radio = mWindows->radio, on] {
    winrt::init_apartment();
    try {
      if (Radio::RequestAccessAsync().get() != RadioAccessStatus::Allowed || radio.SetStateAsync(on ? RadioState::On : RadioState::Off).get() != RadioAccessStatus::Allowed)
        qWarning("bluetooth: Windows doesn't let the radio be switched");
    } catch (const winrt::hresult_error& e) {
      qWarning("bluetooth: %s", qPrintable(str(e.message())));
    }
  }).detach();
}

void Bluetooth::scan(bool on) {
  if (!mWindows || on == mAdapter.scanning || (on && !mAdapter.on)) return;
  mAdapter.scanning = on;
  if (on) {
    try {
      for (const wchar_t* protocol : {kClassic, kLowEnergy}) mWindows->nearby.push_back(mWindows->watch(protocol, L"", true));
    } catch (const winrt::hresult_error& e) {
      qWarning("bluetooth: can't scan: %s", qPrintable(str(e.message())));
    }
  } else {
    Windows::end(mWindows->nearby);
    QStringList strangers;
    for (const BluetoothDevice* d : std::as_const(mItems))
      if (!d->isPaired && !d->pairing)
        for (const auto& side : d->sides) strangers << side.id;
    for (const QString& id : strangers) gone(id, true);
  }
  emit mAdapter.discoveringChanged();
}

void Bluetooth::act(BluetoothDevice* device, int state, std::function<bool()> work) {
  if (!device || device->state == 2 || device->state == 3) return;
  const bool was = device->connected();
  device->state = state;
  emit device->stateChanged();
  if (was) emit device->connectedChanged();
  std::thread([self = QPointer(this), target = QPointer(device), work = std::move(work)] {
    winrt::init_apartment();
    bool ok = false;
    try {
      ok = work();
    } catch (const winrt::hresult_error& e) {
      qWarning("bluetooth: %s", qPrintable(str(e.message())));
    }
    // Windows says by itself when it is done; this is for when nothing came of it.
    if (ok) Sleep(8000);
    QMetaObject::invokeMethod(QCoreApplication::instance(), [self, target] {
      if (!self || !target || (target->state != 2 && target->state != 3)) return;
      target->state = 0;
      self->settle(target);
      emit target->stateChanged();
    }, Qt::QueuedConnection);
  }).detach();
}

void Bluetooth::connectDevice(BluetoothDevice* device) {
  if (!device || device->connected()) return;
  if (!device->isPaired) return pairDevice(device);
  QStringList containers;
  for (const auto& side : std::as_const(device->sides)) containers << side.container;
  act(device, 3, [containers, address = hexOf(device->address).toULongLong(nullptr, 16)] {
    if (audioLink(containers, true)) return true;
    // Anything else connects by itself when it is on; asking what it offers calls it up.
    const auto classic = winrt::Windows::Devices::Bluetooth::BluetoothDevice::FromBluetoothAddressAsync(address).get();
    return classic && classic.GetRfcommServicesAsync(winrt::Windows::Devices::Bluetooth::BluetoothCacheMode::Uncached).get().Services().Size() > 0;
  });
}

void Bluetooth::disconnectDevice(BluetoothDevice* device) {
  if (!device || !device->connected()) return;
  QStringList containers;
  for (const auto& side : std::as_const(device->sides)) containers << side.container;
  act(device, 2, [containers, address = device->address] {
    const bool audio = audioLink(containers, false);
    return dropLink(address) || audio;
  });
}

void Bluetooth::pairDevice(BluetoothDevice* device) {
  if (!device || device->isPaired || device->pairing || device->sides.isEmpty()) return;
  const QString id = device->sides.value(QString::fromWCharArray(kClassic), device->sides.constBegin().value()).id;
  device->pairing = true;
  emit device->pairingChanged();
  std::thread([target = QPointer(device), id = winrt::hstring(id.toStdWString())] {
    winrt::init_apartment();
    bool code = false;
    try {
      const auto custom = DeviceInformation::CreateFromIdAsync(id, nullptr, DeviceInformationKind::AssociationEndpoint).get().Pairing().Custom();
      // Only what needs no code: a code is for the user to compare, on Windows' page.
      custom.PairingRequested([&code](auto&&, const DevicePairingRequestedEventArgs& asked) {
        if (asked.PairingKind() == DevicePairingKinds::ConfirmOnly) asked.Accept();
        else code = true;
      });
      const auto kinds = DevicePairingKinds::ConfirmOnly | DevicePairingKinds::ConfirmPinMatch | DevicePairingKinds::DisplayPin | DevicePairingKinds::ProvidePin;
      const auto status = custom.PairAsync(kinds).get().Status();
      if (status != DevicePairingResultStatus::Paired && status != DevicePairingResultStatus::AlreadyPaired) qInfo("bluetooth: not paired (%d)", int(status));
    } catch (const winrt::hresult_error& e) {
      qWarning("bluetooth: %s", qPrintable(str(e.message())));
    }
    if (code) openSettings();
    QMetaObject::invokeMethod(QCoreApplication::instance(), [target] {
      if (!target) return;
      target->pairing = false;
      emit target->pairingChanged();
    }, Qt::QueuedConnection);
  }).detach();
}

void Bluetooth::forgetDevice(BluetoothDevice* device) {
  if (!device || !device->isPaired) return;
  QStringList ids;
  for (const auto& side : std::as_const(device->sides))
    if (side.paired) ids << side.id;
  std::thread([ids] {
    winrt::init_apartment();
    for (const QString& id : ids) {
      try {
        DeviceInformation::CreateFromIdAsync(winrt::hstring(id.toStdWString()), nullptr, DeviceInformationKind::AssociationEndpoint).get().Pairing().UnpairAsync().get();
      } catch (const winrt::hresult_error& e) {
        qWarning("bluetooth: %s", qPrintable(str(e.message())));
      }
    }
  }).detach();
}

BluetoothAdapter::BluetoothAdapter(Bluetooth* owner) : mOwner(owner) {}
void BluetoothAdapter::setEnabled(bool enabled) { if (enabled != on) mOwner->setPower(enabled); }
void BluetoothAdapter::setDiscovering(bool scan) { mOwner->scan(scan); }
QObject* BluetoothAdapter::devices() { return mOwner->devices(); }

void BluetoothDevice::connect() { if (gBluetooth) gBluetooth->connectDevice(this); }
void BluetoothDevice::disconnect() { if (gBluetooth) gBluetooth->disconnectDevice(this); }
void BluetoothDevice::pair() { if (gBluetooth) gBluetooth->pairDevice(this); }
void BluetoothDevice::forget() { if (gBluetooth) gBluetooth->forgetDevice(this); }

} // namespace winakase::qs
