#include <initguid.h>
#include <windows.h>

#include <winioctl.h>

#include <batclass.h>
#include <setupapi.h>

#include "battery.h"

#include "io.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <cmath>
#include <vector>

namespace winakase::qs {
namespace {

// Every battery that powers the machine, taken together.
Battery read() {
  Battery all;
  HDEVINFO devices = SetupDiGetClassDevsW(&GUID_DEVICE_BATTERY, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (devices == INVALID_HANDLE_VALUE) return all;
  SP_DEVICE_INTERFACE_DATA item{sizeof(item)};
  for (DWORD i = 0; SetupDiEnumDeviceInterfaces(devices, nullptr, &GUID_DEVICE_BATTERY, i, &item); i++) {
    DWORD size = 0;
    SetupDiGetDeviceInterfaceDetailW(devices, &item, nullptr, 0, &size, nullptr);
    if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
    std::vector<BYTE> room(size);
    auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(room.data());
    detail->cbSize = sizeof(*detail);
    if (!SetupDiGetDeviceInterfaceDetailW(devices, &item, detail, size, nullptr, nullptr)) continue;
    HANDLE battery = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (battery == INVALID_HANDLE_VALUE) continue;
    DWORD got = 0, wait = 0;
    BATTERY_QUERY_INFORMATION query{};
    BATTERY_INFORMATION info{};
    BATTERY_WAIT_STATUS ask{};
    BATTERY_STATUS status{};
    if (DeviceIoControl(battery, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &query.BatteryTag, sizeof(query.BatteryTag), &got, nullptr) && query.BatteryTag) {
      query.InformationLevel = BatteryInformation;
      ask.BatteryTag = query.BatteryTag;
      // A UPS counts in percent, and isn't the machine's own.
      if (DeviceIoControl(battery, IOCTL_BATTERY_QUERY_INFORMATION, &query, sizeof(query), &info, sizeof(info), &got, nullptr) &&
          (info.Capabilities & BATTERY_SYSTEM_BATTERY) && !(info.Capabilities & BATTERY_CAPACITY_RELATIVE) &&
          DeviceIoControl(battery, IOCTL_BATTERY_QUERY_STATUS, &ask, sizeof(ask), &status, sizeof(status), &got, nullptr)) {
        all.present = true;
        all.charging |= (status.PowerState & BATTERY_CHARGING) != 0;
        all.discharging |= (status.PowerState & BATTERY_DISCHARGING) != 0;
        all.online |= (status.PowerState & BATTERY_POWER_ON_LINE) != 0;
        if (status.Capacity != BATTERY_UNKNOWN_CAPACITY) all.energy += status.Capacity / 1000.0;
        all.full += info.FullChargedCapacity / 1000.0;
        all.design += info.DesignedCapacity / 1000.0;
        if (status.Rate != LONG(BATTERY_UNKNOWN_RATE)) all.rate += std::abs(double(status.Rate)) / 1000.0;
        all.cycles = (std::max)(all.cycles, int(info.CycleCount));
      }
    }
    CloseHandle(battery);
  }
  SetupDiDestroyDeviceInfoList(devices);
  return all;
}

// Omarchy's own words, in the language its files name (omarchy-i18n).
struct Words {
  QJsonObject mine, english;
  QString decimal = QStringLiteral(".");
  Words() {
    const QString dir = nativePath(qEnvironmentVariable("OMARCHY_PATH")) + QStringLiteral("/default/i18n/");
    const auto load = [](const QString& path) {
      QFile file(path);
      return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
    };
    QFile chosen(nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.config/omarchy/language"));
    const QString language = chosen.open(QIODevice::ReadOnly) ? QString::fromUtf8(chosen.readLine()).trimmed() : QString();
    english = load(dir + QStringLiteral("en/cli.json"));
    static const QRegularExpression valid(QStringLiteral("^[a-z]{2,3}(-[A-Za-z]{2})?$"));
    if (language == QLatin1String("en") || !valid.match(language).hasMatch()) return;
    mine = load(dir + language + QStringLiteral("/cli.json"));
    const QString point = load(dir + QStringLiteral("locales.json")).value(language).toObject().value(QStringLiteral("decimal")).toString();
    if (!mine.isEmpty() && !point.isEmpty()) decimal = point;
  }
  QString say(const char* key, const QStringList& args = {}) const {
    const QString id = QLatin1String(key);
    QString text = mine.value(id).toString(english.value(id).toString());
    for (qsizetype i = args.size(); i > 0; i--) text.replace(QLatin1Char('%') + QString::number(i), args[i - 1]);
    return text;
  }
  QString number(QString value) const { return value.replace(QLatin1Char('.'), decimal); }
  QString duration(int minutes) const {
    if (minutes <= 0) return {};
    const QString h = QString::number(minutes / 60), m = QString::number(minutes % 60);
    if (minutes < 60) return say("battery.durationMinutes", {m});
    return minutes % 60 ? say("battery.durationHoursMinutes", {h, m}) : say("battery.durationHours", {h});
  }
};

} // namespace

Battery readBattery() {
  Battery b = read();
  b.present = b.present && b.full > 0;
  if (!b.present) return b;
  b.percent = qBound(0, int(b.energy / b.full * 100 + 0.5), 100);
  const bool idle = b.rate <= 0.2;
  // On the charger and not charging: full, or the maker's own charge limit holds it there.
  b.state = b.online && !b.charging && b.percent >= 99 && (!b.discharging || idle) ? Battery::FullyCharged
            : b.charging                                                           ? Battery::Charging
            : b.discharging || !b.online                                           ? Battery::Discharging
                                                                                   : Battery::PendingCharge;
  if (!idle && (b.state == Battery::Charging || b.state == Battery::Discharging))
    b.seconds = int((b.charging ? b.full - b.energy : b.energy) / b.rate * 3600 + 0.5);
  return b;
}

QString batteryStatus(bool forShell) {
  const Battery b = readBattery();
  if (!b.present) return {};
  const Words words;
  const int percent = b.percent;
  const bool idle = b.rate <= 0.2, full = b.state == Battery::FullyCharged, holding = b.state == Battery::PendingCharge;
  const char* state = full ? "fully-charged" : b.state == Battery::Charging ? "charging" : "discharging";
  const int minutes = int(b.seconds / 60.0 + 0.5);
  const QString time = words.duration(minutes);
  QString rate = QString::number(b.rate, 'f', 1);
  if (rate.endsWith(QLatin1String(".0"))) rate.chop(2);
  const QString capacity = QString::number(int(b.full));

  if (forShell) {
    QStringList lines{QStringLiteral("percentage\t%1%").arg(percent), QStringLiteral("state\t") + QLatin1String(holding ? "holding" : state),
                      QStringLiteral("rate\t%1W").arg(rate), QStringLiteral("size\t%1Wh").arg(capacity), QStringLiteral("time\t") + time};
    if (b.design > 0) lines << QStringLiteral("health\t%1%").arg(qBound(1, int(b.full / b.design * 100 + 0.5), 100));
    if (b.cycles > 0) lines << QStringLiteral("cycles\t%1").arg(b.cycles);
    lines << QStringLiteral("limit_supported\t0"); // no API of Windows sets one
    return lines.join(QLatin1Char('\n'));
  }
  QStringList parts{words.say("battery.statusLabel", {QString::number(percent)})};
  if (holding) parts << words.say("battery.holdingAt", {QStringLiteral("%1%").arg(percent)});
  else if (full) parts << words.say("battery.fullyCharged");
  else if (!time.isEmpty()) parts << words.say(b.charging ? "battery.toFull" : "battery.timeLeft", {time});
  const QChar gap(0xa0);
  QString power = capacity + QStringLiteral("Wh");
  if (!holding && !full && !idle)
    power = QChar(b.charging ? 0xf062 : 0xf063) + QString(gap) + words.number(rate) + QLatin1Char('W') + gap + QLatin1Char('/') + gap + power;
  parts << power;
  return parts.join(QStringLiteral("  \u00b7  "));
}

} // namespace winakase::qs
