#include <initguid.h>
#include <windows.h>

#include <powersetting.h>
#include <powrprof.h>

#include "power.h"

#include "battery.h"

#include <cmath>

namespace winakase::qs {
namespace {

PowerProfiles* gProfiles = nullptr;

bool onBatteryNow() {
  SYSTEM_POWER_STATUS status{};
  return GetSystemPowerStatus(&status) && status.ACLineStatus == 0;
}

// Not in every Windows, so looked up.
template <typename F> F power(const char* name) {
  static const HMODULE dll = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return dll ? reinterpret_cast<F>(GetProcAddress(dll, name)) : nullptr;
}

// Windows' power modes, by PowerProfile's numbers: best efficiency, balanced, best performance.
constexpr GUID kModes[] = {{0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}},
                           {},
                           {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}}};

int readMode(bool battery) {
  const auto get = power<DWORD(WINAPI*)(GUID*)>(battery ? "PowerGetUserConfiguredDCPowerMode" : "PowerGetUserConfiguredACPowerMode");
  GUID mode{};
  if (!get || get(&mode) != ERROR_SUCCESS) return -1;
  for (int i = 0; i < 3; i++)
    if (IsEqualGUID(mode, kModes[i])) return i;
  return 1; // a maker's own
}

ULONG CALLBACK powerChanged(void* context, ULONG, void*) {
  QMetaObject::invokeMethod(static_cast<UPower*>(context), "refresh", Qt::QueuedConnection);
  return ERROR_SUCCESS;
}

void CALLBACK modeChanged(EFFECTIVE_POWER_MODE, void* context) {
  QMetaObject::invokeMethod(static_cast<PowerProfiles*>(context), "refresh", Qt::QueuedConnection);
}

} // namespace

UPower::~UPower() {
  for (void* handle : mNotify) PowerSettingUnregisterNotification(handle);
}

void UPower::start() {
  refresh();
  DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS to{powerChanged, this};
  for (const GUID* setting : {&GUID_ACDC_POWER_SOURCE, &GUID_BATTERY_PERCENTAGE_REMAINING}) {
    HPOWERNOTIFY handle = nullptr;
    if (PowerSettingRegisterNotification(setting, DEVICE_NOTIFY_CALLBACK, &to, &handle) == ERROR_SUCCESS) mNotify << handle;
  }
  // The rate and the time left: Windows doesn't tell of those.
  connect(&mTimer, &QTimer::timeout, this, &UPower::refresh);
  if (mDevice.isPresent) mTimer.start(30000);
}

void UPower::refresh() {
  const Battery b = readBattery();
  const auto put = [this](auto& field, auto value, void (UPowerDevice::*changed)()) {
    if (field == value) return false;
    field = value;
    emit(mDevice.*changed)();
    return true;
  };
  // The source first: what listens to the battery's changes asks for it.
  if (const bool battery = onBatteryNow(); battery != mOnBattery) {
    mOnBattery = battery;
    emit onBatteryChanged();
    if (gProfiles) gProfiles->refresh(); // each source has its own mode
  }
  put(mDevice.energy, b.energy, &UPowerDevice::energyChanged);
  put(mDevice.energyCapacity, b.full, &UPowerDevice::energyCapacityChanged);
  put(mDevice.changeRate, b.rate, &UPowerDevice::changeRateChanged);
  put(mDevice.timeToEmpty, b.state == Battery::Discharging ? qreal(b.seconds) : 0.0, &UPowerDevice::timeToEmptyChanged);
  put(mDevice.timeToFull, b.state == Battery::Charging ? qreal(b.seconds) : 0.0, &UPowerDevice::timeToFullChanged);
  put(mDevice.healthPercentage, b.design > 0 ? qMin(100.0, std::round(b.full / b.design * 100)) : 0.0, &UPowerDevice::healthChanged);
  put(mDevice.percentage, b.percent / 100.0, &UPowerDevice::percentageChanged);
  put(mDevice.state, int(b.state), &UPowerDevice::stateChanged);
  if (put(mDevice.isPresent, b.present, &UPowerDevice::isPresentChanged))
    mDevices.setValues(b.present ? QList<QObject*>{&mDevice} : QList<QObject*>{});
}

PowerProfiles::PowerProfiles(QObject* parent) : QObject(parent) { gProfiles = this; }

PowerProfiles::~PowerProfiles() {
  gProfiles = nullptr;
  if (const auto stop = power<HRESULT(WINAPI*)(VOID*)>("PowerUnregisterFromEffectivePowerModeNotifications"); stop && mNotify) stop(mNotify);
}

PowerProfiles* PowerProfiles::instance() { return gProfiles; }

QStringList PowerProfiles::names() { return {QStringLiteral("power-saver"), QStringLiteral("balanced"), QStringLiteral("performance")}; }

void PowerProfiles::start() {
  refresh();
  if (const auto listen = power<HRESULT(WINAPI*)(ULONG, EFFECTIVE_POWER_MODE_CALLBACK*, VOID*, VOID**)>("PowerRegisterForEffectivePowerModeNotifications"))
    listen(EFFECTIVE_POWER_MODE_V2, modeChanged, this, &mNotify);
}

void PowerProfiles::refresh() {
  const int now = readMode(onBatteryNow());
  if (now == mProfile) return;
  mProfile = now;
  emit profileChanged();
}

void PowerProfiles::setProfile(int profile) { set(profile, {}); }

bool PowerProfiles::set(int profile, const QString& source) {
  if (profile < 0 || profile > 2 || !supported()) return false;
  const bool battery = source == QLatin1String("battery") || (source != QLatin1String("ac") && onBatteryNow());
  const auto put = power<DWORD(WINAPI*)(const GUID*)>(battery ? "PowerSetUserConfiguredDCPowerMode" : "PowerSetUserConfiguredACPowerMode");
  const DWORD error = put ? put(&kModes[profile]) : ERROR_NOT_SUPPORTED;
  if (error != ERROR_SUCCESS) qWarning("power: Windows keeps its mode (%lu)", error);
  refresh();
  return error == ERROR_SUCCESS;
}

} // namespace winakase::qs
