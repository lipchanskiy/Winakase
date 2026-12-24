#include <windows.h>

#include <ole2.h>
#define COM_NO_WINDOWS_H // or the headers below take our own windows.h
#include <comdef.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <highlevelmonitorconfigurationapi.h>
#include <magnification.h>
#include <physicalmonitorenumerationapi.h>

#include "display.h"

#include "arrange.h"
#include "hyprland.h"
#include "wm/zoom.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace winakase::qs::display {
namespace {

struct Screen {
  int level = -1;
  bool internal = false, asked = false;
};

std::mutex gLock;
std::condition_variable gWake;
QHash<QString, Screen> gScreens; // by name, "DISPLAY1"
QHash<QString, int> gWanted;     // levels to set
bool gRead = true, gQuit = false;
std::thread gThread;
int gKelvin = 6500;

// The names of the screens built into the machine.
QStringList internalScreens() {
  UINT32 paths = 0, modes = 0;
  QStringList names;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) return names;
  std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
  std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
  if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr) != ERROR_SUCCESS) return names;
  for (UINT32 i = 0; i < paths; i++) {
    const auto how = path[i].targetInfo.outputTechnology;
    if (how != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL && how != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED &&
        how != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED && how != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS)
      continue;
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path[i].sourceInfo.adapterId, path[i].sourceInfo.id};
    if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS) names << QString::fromWCharArray(source.viewGdiDeviceName).section(QLatin1Char('\\'), -1);
  }
  return names;
}

// The built-in panel, through WMI: its driver answers administrators only.
class Panel {
public:
  // Reads with level < 0, else sets; gives the level, or -1.
  int ask(int level) {
    if (!mRoot && !connect()) return -1;
    ComPtr<IWbemClassObject> now = first(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
    if (!now) return -1;
    if (level < 0) {
      _variant_t value;
      return SUCCEEDED(now->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr)) ? int(value.bVal) : -1;
    }
    ComPtr<IWbemClassObject> methods = first(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE"), type, in, args;
    if (!methods || FAILED(mRoot->GetObject(_bstr_t(L"WmiMonitorBrightnessMethods"), 0, nullptr, &type, nullptr)) ||
        FAILED(type->GetMethod(L"WmiSetBrightness", 0, &in, nullptr)) || !in || FAILED(in->SpawnInstance(0, &args)))
      return -1;
    _variant_t path, wait(0L), value;
    value.vt = VT_UI1;
    value.bVal = BYTE(level);
    if (FAILED(methods->Get(L"__PATH", 0, &path, nullptr, nullptr)) || path.vt != VT_BSTR) return -1;
    if (FAILED(args->Put(L"Timeout", 0, &wait, 0)) || FAILED(args->Put(L"Brightness", 0, &value, 0))) return -1;
    return SUCCEEDED(mRoot->ExecMethod(path.bstrVal, _bstr_t(L"WmiSetBrightness"), 0, nullptr, args.Get(), nullptr, nullptr)) ? level : -1;
  }

private:
  bool connect() {
    ComPtr<IWbemLocator> locator;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator)))) return false;
    if (FAILED(locator->ConnectServer(_bstr_t(L"ROOT\\WMI"), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &mRoot))) return false;
    CoSetProxyBlanket(mRoot.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return true;
  }
  ComPtr<IWbemClassObject> first(const wchar_t* query) {
    ComPtr<IEnumWbemClassObject> found;
    ComPtr<IWbemClassObject> object;
    ULONG count = 0;
    if (SUCCEEDED(mRoot->ExecQuery(_bstr_t(L"WQL"), _bstr_t(query), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &found))) {
      CoSetProxyBlanket(found.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
      found->Next(3000, 1, &object, &count);
    }
    return object;
  }
  ComPtr<IWbemServices> mRoot;
};

// A monitor of its own, over DDC/CI. The same way.
int monitor(HMONITOR handle, int level) {
  DWORD count = 0;
  if (!GetNumberOfPhysicalMonitorsFromHMONITOR(handle, &count) || !count) return -1;
  std::vector<PHYSICAL_MONITOR> physical(count);
  if (!GetPhysicalMonitorsFromHMONITOR(handle, count, physical.data())) return -1;
  DWORD low = 0, now = 0, high = 0;
  int result = -1;
  if (GetMonitorBrightness(physical[0].hPhysicalMonitor, &low, &now, &high) && high > low) {
    result = qRound((now - low) * 100.0 / (high - low));
    if (level >= 0) result = SetMonitorBrightness(physical[0].hPhysicalMonitor, low + DWORD(std::lround(level * (high - low) / 100.0))) ? level : -1;
  }
  DestroyPhysicalMonitors(count, physical.data());
  return result;
}

QHash<QString, HMONITOR> handles() {
  QHash<QString, HMONITOR> all;
  EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM to) -> BOOL {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(m, &info)) reinterpret_cast<QHash<QString, HMONITOR>*>(to)->insert(QString::fromWCharArray(info.szDevice).section(QLatin1Char('\\'), -1), m);
    return TRUE;
  }, reinterpret_cast<LPARAM>(&all));
  return all;
}

void ask() {
  Panel panel;
  std::unique_lock hold(gLock);
  while (true) {
    gWake.wait(hold, [] { return gQuit || gRead || !gWanted.isEmpty(); });
    if (gQuit) return;
    const QHash<QString, int> wanted = std::exchange(gWanted, {});
    const bool read = std::exchange(gRead, false);
    QHash<QString, Screen> screens = gScreens;
    hold.unlock();

    const auto here = handles();
    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it)
      if (here.contains(it.key()) && (screens.value(it.key()).internal ? panel.ask(it.value()) : monitor(here.value(it.key()), it.value())) < 0)
        qWarning("display: %s didn't take the brightness", qPrintable(it.key()));
    if (read) {
      const QStringList internal = internalScreens();
      QHash<QString, Screen> now;
      for (auto it = here.cbegin(); it != here.cend(); ++it) {
        Screen s = screens.value(it.key());
        s.internal = internal.contains(it.key());
        // One that had no answer the first time isn't asked every few seconds.
        if (!s.asked || s.level >= 0) s.level = s.internal ? panel.ask(-1) : monitor(it.value(), -1);
        s.asked = true;
        now.insert(it.key(), s);
      }
      screens = now;
    }

    hold.lock();
    if (!read) continue;
    // A level chosen meanwhile is newer than the one read.
    for (auto it = gWanted.cbegin(); it != gWanted.cend(); ++it)
      if (screens.contains(it.key())) screens[it.key()].level = it.value();
    gScreens = screens;
  }
}

void work() {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ask();
  if (SUCCEEDED(com)) CoUninitialize();
}

// How much of red, green and blue is left at a temperature, against daylight's
// (Tanner Helland's fit of the black body).
void warmth(int kelvin, float (&rgb)[3]) {
  const auto at = [](double k, double (&c)[3]) {
    k /= 100;
    c[0] = k <= 66 ? 255 : 329.698727446 * std::pow(k - 60, -0.1332047592);
    c[1] = k <= 66 ? 99.4708025861 * std::log(k) - 161.1195681661 : 288.1221695283 * std::pow(k - 60, -0.0755148492);
    c[2] = k >= 66 ? 255 : k <= 19 ? 0 : 138.5177312231 * std::log(k - 10) - 305.0447927307;
  };
  double c[3], day[3];
  at(kelvin, c);
  at(6500, day);
  for (int i = 0; i < 3; i++) rgb[i] = float(qBound(0.0, c[i] / day[i], 1.0));
}

} // namespace

void start() { gThread = std::thread(work); }

void stop() {
  if (!gThread.joinable()) return;
  {
    std::lock_guard hold(gLock);
    gQuit = true;
  }
  gWake.notify_one();
  gThread.join();
}

int brightness(const QString& screen) {
  std::lock_guard hold(gLock);
  return gScreens.value(screen).level;
}

bool setBrightness(const QString& screen, int percent) {
  {
    std::lock_guard hold(gLock);
    const auto it = gScreens.find(screen);
    if (it == gScreens.end() || it->level < 0) return false;
    it->level = qBound(1, percent, 100);
    gWanted.insert(screen, it->level); // a slider's moves: only the last one counts
  }
  gWake.notify_one();
  return true;
}

void readAgain() {
  {
    std::lock_guard hold(gLock);
    gRead = true;
  }
  gWake.notify_one();
}

QByteArray state() {
  QHash<QString, Screen> screens;
  {
    std::lock_guard hold(gLock);
    screens = gScreens;
  }
  readAgain();
  auto* hyprland = Hyprland::instance();
  if (!hyprland) return {};
  const auto level = [&](const QString& name) { return screens.value(name).level; };
  QString internal, external, focused;
  qreal scale = 1;
  QJsonArray list;
  const QJsonArray monitors = QJsonDocument::fromJson(hyprland->json(QStringLiteral("monitors"))).array();
  // Hyprland's places are in logical pixels.
  QList<QRect> places;
  QList<QSize> sizes;
  for (const QJsonValue& m : monitors) {
    const QRect r(m[QStringLiteral("x")].toInt(), m[QStringLiteral("y")].toInt(), m[QStringLiteral("width")].toInt(), m[QStringLiteral("height")].toInt());
    const double by = arrange::panelScale(m[QStringLiteral("scale")].toDouble(1), r.width(), r.height());
    places << r;
    sizes << QSize(qRound(r.width() / by), qRound(r.height() / by));
  }
  places = arrange::carry(places, sizes);
  QRect all;
  for (const QRect& r : std::as_const(places)) all |= r;
  const auto entry = [&](QJsonObject about, const QJsonObject& from, const QPoint& at) {
    const QString name = about.value(QStringLiteral("name")).toString();
    const int width = from.value(QStringLiteral("width")).toInt(), height = from.value(QStringLiteral("height")).toInt();
    const bool turned = about.value(QStringLiteral("transform")).toInt() % 2;
    about.insert(QStringLiteral("enabled"), true);
    about.insert(QStringLiteral("width"), turned ? height : width);
    about.insert(QStringLiteral("height"), turned ? width : height);
    about.insert(QStringLiteral("scale"), arrange::panelScale(from.value(QStringLiteral("scale")).toDouble(1), width, height));
    about.insert(QStringLiteral("x"), at.x());
    about.insert(QStringLiteral("y"), at.y());
    about.insert(QStringLiteral("brightness"), level(name) < 0 ? QJsonValue() : QJsonValue(level(name)));
    list << about;
  };
  for (int i = 0; i < monitors.size(); i++) {
    const QJsonObject from = monitors[i].toObject();
    const QString name = from.value(QStringLiteral("name")).toString();
    if (from.value(QStringLiteral("focused")).toBool()) {
      focused = name;
      scale = arrange::panelScale(from.value(QStringLiteral("scale")).toDouble(1), from.value(QStringLiteral("width")).toInt(), from.value(QStringLiteral("height")).toInt());
    }
    QString& first = screens.value(name).internal ? internal : external;
    if (first.isEmpty()) first = name;
    QJsonObject about = arrange::describe(name);
    about.insert(QStringLiteral("name"), name);
    about.insert(QStringLiteral("focused"), from.value(QStringLiteral("focused")));
    if (about.value(QStringLiteral("model")).toString().isEmpty()) about.insert(QStringLiteral("model"), from.value(QStringLiteral("description")).toString().trimmed());
    entry(about, from, places.value(i).topLeft() - all.topLeft());
  }
  const auto mirrors = arrange::mirrors();
  for (QJsonObject about : mirrors) {
    for (int i = 0; i < monitors.size(); i++)
      if (monitors[i][QStringLiteral("name")] == about.value(QStringLiteral("mirrorOf"))) entry(about, monitors[i].toObject(), places.value(i).topLeft() - all.topLeft());
    if (external.isEmpty()) external = about.value(QStringLiteral("name")).toString();
  }
  const QStringList lines{level(focused) < 0 ? QString() : QString::number(level(focused)), internal, external, internal, QString(), focused,
                          QString::number(scale), QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)),
                          mirrors.isEmpty() ? QString() : QStringLiteral("on")};
  return lines.join(QLatin1Char('\n')).toUtf8() + '\n';
}

int temperature() { return gKelvin; }

bool setTemperature(int kelvin) {
  kelvin = qBound(1000, kelvin, 6500);
  float rgb[3];
  warmth(kelvin, rgb);
  MAGCOLOREFFECT effect{};
  for (int i = 0; i < 5; i++) effect.transform[i][i] = i < 3 ? rgb[i] : 1.0f;
  if (!wm::magnifier() || !MagSetFullscreenColorEffect(&effect)) {
    qWarning("display: Windows refused the night light (%lu)", GetLastError());
    return false;
  }
  gKelvin = kelvin;
  return true;
}

} // namespace winakase::qs::display
