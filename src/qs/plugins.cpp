#include "../own_commands.h"

#include "plugins.h"

#include "commands.h"
#include "io.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJSEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSet>

#include <psapi.h>
#include <winioctl.h>
#include <winternl.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace winakase::qs::plugins {

namespace {

QString listPath() { return nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.config/winakase/plugins-allowed"); }

QSet<QString> readList() {
  QSet<QString> ids;
  if (QFile f(listPath()); f.open(QIODevice::ReadOnly | QIODevice::Text))
    for (const QString& line : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) ids << line.trimmed();
  return ids;
}

} // namespace

QString caller(QObject* object) {
  static const QRegularExpression folder(QStringLiteral("/\\.config/[^/]+/plugins/([^/]+)/"));
  const QString home = posixPath(nativePath(qEnvironmentVariable("HOME")));
  const auto in = [&](const QString& where) {
    const qsizetype at = where.indexOf(home + QStringLiteral("/.config/"), 0, Qt::CaseInsensitive);
    return at < 0 ? QString() : folder.match(where, at).captured(1);
  };
  if (const QQmlContext* context = qmlContext(object))
    if (const QString id = in(context->baseUrl().toString()); !id.isEmpty()) return id;
  QJSEngine* engine = qjsEngine(object);
  return engine ? in(engine->evaluate(QStringLiteral("new Error().stack")).toString()) : QString();
}

bool allowed(const QString& id) {
  if (id == QLatin1String("winakase.tray")) return true; // Winakase puts it there itself
  static QSet<QString> ids;
  static QDateTime read;
  const QDateTime changed = QFileInfo(listPath()).lastModified();
  if (changed != read) {
    ids = readList();
    read = changed;
  }
  return ids.contains(id);
}

bool allow(const QString& id, bool may) {
  static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
  if (!valid.match(id).hasMatch()) return false;
  QSet<QString> ids = readList();
  if (may) ids << id;
  else ids.remove(id);
  QStringList sorted = ids.values();
  sorted.sort();
  QFile f(listPath());
  return f.open(QIODevice::WriteOnly) && f.write((sorted.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8()) > 0;
}

namespace {

// What a plugin may do unasked: read the desktop's state, show something, open a web page.
bool harmless(const QStringList& wrapped) {
  const QStringList command = unwrapCommand(wrapped);
  const QString name = command.value(0).section(QLatin1Char('/'), -1);
  const auto web = [](const QString& url) { return url.startsWith(QLatin1String("https://")) || url.startsWith(QLatin1String("http://")); };
  if (name == QLatin1String("hyprctl")) return !command.contains(QLatin1String("eval")) && !command.join(QLatin1Char(' ')).contains(QLatin1String("exec"));
  if (name == QLatin1String("xdg-open") || name == QLatin1String("winakase-open") || name == QLatin1String("omarchy-launch-browser")) return command.size() == 2 && web(command[1]);
  if (name == QLatin1String("omarchy-notification-send"))
    return std::none_of(command.begin(), command.end(), [](const QString& a) { return a.startsWith(QLatin1String("--action")) || a.startsWith(QLatin1String("--exec")) || a == QLatin1String("--"); });
  if (name == QLatin1String("omarchy-shell")) {
    static const QSet<QString> shell{QStringLiteral("summon"), QStringLiteral("hide"), QStringLiteral("toggle"), QStringLiteral("listPlugins")};
    const int at = command.value(1) == QLatin1String("-q") ? 2 : 1;
    return command.value(at) == QLatin1String("shell") ? shell.contains(command.value(at + 1)) : command.value(at).startsWith(QLatin1String("omarchy."));
  }
  if (name == QLatin1String("curl")) { // a request, as XMLHttpRequest makes one; no files
    static const QRegularExpression plain(QStringLiteral("^(-[sSfLkGgi46]+|--(silent|show-error|fail|location|compressed|get))$"));
    static const QRegularExpression valued(QStringLiteral("^(-[sSfL]*[mHA]|--(max-time|connect-timeout|retry|header|user-agent))$"));
    for (int i = 1; i < command.size(); i++) {
      if (valued.match(command[i]).hasMatch() && !command.value(i + 1).startsWith(QLatin1Char('@'))) i++;
      else if (!plain.match(command[i]).hasMatch() && !web(command[i])) return false;
    }
    return true;
  }
  static const QRegularExpression names(QStringLiteral(
      "^omarchy-(osd|monitor-state|network-status|network-wifi-connected|menu-keybindings|battery-(status|present)|weather-(status|icon)|"
      "audio-(output-(volume|sink)|sink-availability)|brightness-display|cmd-(present|missing)|pkg-(present|missing)|powerprofiles-list|"
      "hyprland-.*-(current|focused|enabled|disabled)|(theme|theme-bg|font|icons)-(current|list)|plugin-(list|catalog)|i18n)$"));
  return names.match(name).hasMatch();
}

void ask(const QString& id, const QString& what) {
  static QSet<QString> asked;
  if (asked.contains(id)) return;
  asked << id;
  qInfo("the plugin %s may not run programs yet; asking", qPrintable(id));
  launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("--sticky"), QStringLiteral("-u"), QStringLiteral("normal"),
                  QStringLiteral("%1 wants to run programs").arg(id), what.toHtmlEscaped(),
                  QStringLiteral("--action"), QStringLiteral("Allow"), QStringLiteral("winakase-plugin-allow"), id,
                  QStringLiteral("--action"), QStringLiteral("Not now"), QStringLiteral("true")});
}

} // namespace

Verdict judge(QObject* object, const QStringList& command) {
  if (command.isEmpty()) return Verdict::Known;
  const QString id = caller(object);
  if (id.isEmpty()) return Verdict::Known;
  if (allowed(id)) return Verdict::Any;
  if (harmless(command)) return Verdict::Known;
  QString shown = command.join(QLatin1Char(' ')).simplified();
  if (shown.size() > 120) shown = shown.left(119) + QStringLiteral("…");
  ask(id, QStringLiteral("The first: %1").arg(shown));
  return Verdict::Stopped;
}

bool mayWrite(QObject* object, const QString& path) {
  const QString id = caller(object);
  if (id.isEmpty()) return true;
  const QString file = QDir::cleanPath(QFileInfo(nativePath(path)).absoluteFilePath()), home = QDir::cleanPath(nativePath(qEnvironmentVariable("HOME")));
  if (!file.compare(QDir::cleanPath(listPath()), Qt::CaseInsensitive)) return false;
  if (allowed(id)) return true;
  const auto under = [&](const QString& dir) { return file.startsWith(home + dir, Qt::CaseInsensitive); };
  if (under(QStringLiteral("/.cache/"))) return true;
  for (const char* root : {"/.config/winakase/", "/.config/omarchy/", "/.local/state/winakase/", "/.local/state/omarchy/"})
    for (const char* plugins : {"plugins/", ""})
      if (under(QString::fromLatin1(root) + QString::fromLatin1(plugins) + id + QLatin1Char('/'))) return true;
  if ((under(QStringLiteral("/.local/state/")) || under(QStringLiteral("/.local/share/"))) && file.contains(id, Qt::CaseInsensitive)) return true;
  ask(id, QStringLiteral("And to write %1").arg(path));
  return false;
}

// ---------------------------------------------------------------- /proc and /sys

namespace {

QByteArray stat() {
  using Query = NTSTATUS(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
  static const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
  SYSTEM_INFO system;
  GetNativeSystemInfo(&system);
  std::vector<SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION> cpus(system.dwNumberOfProcessors);
  if (!query || query(8, cpus.data(), ULONG(cpus.size() * sizeof cpus[0]), nullptr) < 0) return {};
  // Windows counts 100 ns, Linux hundredths of a second; kernel time here has the idle in it.
  QByteArray lines;
  long long user = 0, kernel = 0, idle = 0;
  const auto line = [](const QByteArray& name, long long u, long long k, long long i) {
    return name + ' ' + QByteArray::number(u / 100000) + " 0 " + QByteArray::number((k - i) / 100000) + ' ' + QByteArray::number(i / 100000) + " 0 0 0 0 0 0\n";
  };
  for (size_t n = 0; n < cpus.size(); n++) {
    const auto& c = cpus[n];
    user += c.UserTime.QuadPart;
    kernel += c.KernelTime.QuadPart;
    idle += c.IdleTime.QuadPart;
    lines += line("cpu" + QByteArray::number(qlonglong(n)), c.UserTime.QuadPart, c.KernelTime.QuadPart, c.IdleTime.QuadPart);
  }
  return line("cpu ", user, kernel, idle) + lines + "btime " + QByteArray::number(QDateTime::currentSecsSinceEpoch() - qint64(GetTickCount64() / 1000)) + '\n';
}

QByteArray meminfo() {
  MEMORYSTATUSEX memory{sizeof memory};
  PERFORMANCE_INFORMATION more{sizeof more};
  if (!GlobalMemoryStatusEx(&memory) || !GetPerformanceInfo(&more, sizeof more)) return {};
  const auto line = [](const char* name, unsigned long long bytes) { return QByteArray(name) + ": " + QByteArray::number(bytes / 1024).rightJustified(11) + " kB\n"; };
  const unsigned long long cached = std::min<unsigned long long>(more.SystemCache * more.PageSize, memory.ullAvailPhys);
  const unsigned long long swap = memory.ullTotalPageFile > memory.ullTotalPhys ? memory.ullTotalPageFile - memory.ullTotalPhys : 0;
  const unsigned long long swapFree = std::min(swap, memory.ullAvailPageFile > memory.ullAvailPhys ? memory.ullAvailPageFile - memory.ullAvailPhys : 0);
  return line("MemTotal", memory.ullTotalPhys) + line("MemFree", memory.ullAvailPhys - cached) + line("MemAvailable", memory.ullAvailPhys) + line("Buffers", 0) +
         line("Cached", cached) + line("Shmem", 0) + line("SReclaimable", 0) + line("SwapTotal", swap) + line("SwapFree", swapFree);
}

// An adapter's name as /proc/net/dev has it.
QByteArray interfaceName(const MIB_IF_ROW2& row) { return QString::fromWCharArray(row.Alias).simplified().replace(QLatin1Char(' '), QLatin1Char('_')).toUtf8(); }

QByteArray netDev() {
  QByteArray out = "Inter-|   Receive                                                |  Transmit\n"
                   " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";
  for (const MIB_IF_ROW2& row : hardwareAdapters()) {
    const auto n = [](ULONG64 v) { return ' ' + QByteArray::number(qulonglong(v)); };
    out += "  " + interfaceName(row) + ':' + n(row.InOctets) + n(row.InUcastPkts) + n(row.InErrors) + n(row.InDiscards) +
           " 0 0 0 0" + n(row.OutOctets) + n(row.OutUcastPkts) + n(row.OutErrors) + n(row.OutDiscards) + " 0 0 0 0\n";
  }
  return out;
}

// Windows keeps no load average: the busy processors, smoothed the way Linux smooths its queue.
QByteArray loadavg() {
  static double load[3] = {};
  static ULONGLONG at = 0, idleBefore = 0, allBefore = 0;
  FILETIME idle, kernel, user;
  if (!GetSystemTimes(&idle, &kernel, &user)) return {};
  const auto n = [](const FILETIME& t) { return ULONGLONG(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
  const ULONGLONG now = GetTickCount64(), all = n(kernel) + n(user);
  SYSTEM_INFO system;
  GetNativeSystemInfo(&system);
  if (all > allBefore) {
    const double busy = system.dwNumberOfProcessors * (1 - double(n(idle) - idleBefore) / double(all - allBefore));
    const double minutes[3] = {1, 5, 15};
    for (int i = 0; i < 3; i++) load[i] = at ? busy + (load[i] - busy) * std::exp(-double(now - at) / 60000 / minutes[i]) : busy;
    at = now, idleBefore = n(idle), allBefore = all;
  }
  return QByteArray::number(load[0], 'f', 2) + ' ' + QByteArray::number(load[1], 'f', 2) + ' ' + QByteArray::number(load[2], 'f', 2) + " 1/1 1\n";
}

QByteArray netRoute() {
  QByteArray out = "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n";
  PMIB_IPFORWARD_TABLE2 table = nullptr;
  if (GetIpForwardTable2(AF_INET, &table) != NO_ERROR) return {};
  std::vector<std::pair<ULONG, QByteArray>> lines;
  for (ULONG i = 0; i < table->NumEntries; i++) {
    const MIB_IPFORWARD_ROW2& route = table->Table[i];
    MIB_IF_ROW2 row{};
    row.InterfaceIndex = route.InterfaceIndex;
    if (route.DestinationPrefix.PrefixLength || GetIfEntry2(&row) != NO_ERROR || row.OperStatus != IfOperStatusUp) continue; // only the ways out
    lines.push_back({route.Metric, interfaceName(row) + "\t00000000\t" + QByteArray::number(quint32(route.NextHop.Ipv4.sin_addr.s_addr), 16).rightJustified(8, '0').toUpper() +
                                       "\t0003\t0\t0\t" + QByteArray::number(quint32(route.Metric)) + "\t00000000\t0\t0\t0\n"});
  }
  FreeMibTable(table);
  std::sort(lines.begin(), lines.end());
  for (const auto& line : lines) out += line.second;
  return out;
}

QByteArray diskstats() {
  QByteArray out;
  for (int n = 0; n < 16; n++) {
    const HANDLE disk = CreateFileW(QStringLiteral("\\\\.\\PhysicalDrive%1").arg(n).toStdWString().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (disk == INVALID_HANDLE_VALUE) continue;
    DISK_PERFORMANCE p{};
    DWORD size = 0;
    if (DeviceIoControl(disk, IOCTL_DISK_PERFORMANCE, nullptr, 0, &p, sizeof p, &size, nullptr)) {
      const auto num = [](LONGLONG v) { return ' ' + QByteArray::number(qlonglong(v)); };
      out += "   8 " + QByteArray::number(n * 16).rightJustified(7) + " sd" + char('a' + n) + num(p.ReadCount) + " 0" + num(p.BytesRead.QuadPart / 512) + num(p.ReadTime.QuadPart / 10000) + num(p.WriteCount) + " 0" +
             num(p.BytesWritten.QuadPart / 512) + num(p.WriteTime.QuadPart / 10000) + num(p.QueueDepth) + num((p.ReadTime.QuadPart + p.WriteTime.QuadPart) / 10000) + " 0\n";
    }
    CloseHandle(disk);
  }
  return out;
}

QByteArray cpuinfo() {
  wchar_t name[128] = {};
  DWORD size = sizeof name, mhz = 0, four = sizeof mhz;
  const wchar_t* key = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
  RegGetValueW(HKEY_LOCAL_MACHINE, key, L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, name, &size);
  RegGetValueW(HKEY_LOCAL_MACHINE, key, L"~MHz", RRF_RT_REG_DWORD, nullptr, &mhz, &four);
  SYSTEM_INFO system;
  GetNativeSystemInfo(&system);
  QByteArray out;
  for (DWORD i = 0; i < system.dwNumberOfProcessors; i++)
    out += "processor\t: " + QByteArray::number(uint(i)) + "\nmodel name\t: " + QString::fromWCharArray(name).trimmed().toUtf8() + "\ncpu MHz\t\t: " + QByteArray::number(uint(mhz)) + ".000\n\n";
  return out;
}

} // namespace

QByteArray linuxFile(const QString& path) {
  if (path == QLatin1String("/proc/stat")) return stat();
  if (path == QLatin1String("/proc/meminfo")) return meminfo();
  if (path == QLatin1String("/proc/net/dev")) return netDev();
  if (path == QLatin1String("/proc/net/route")) return netRoute();
  if (path == QLatin1String("/proc/loadavg")) return loadavg();
  if (path == QLatin1String("/proc/diskstats")) return diskstats();
  if (path == QLatin1String("/etc/hostname")) return QSysInfo::machineHostName().toUtf8() + '\n';
  if (path == QLatin1String("/proc/cpuinfo")) return cpuinfo();
  if (path == QLatin1String("/proc/uptime")) {
    const QByteArray up = QByteArray::number(double(GetTickCount64()) / 1000, 'f', 2);
    return up + ' ' + up + '\n';
  }
  static const QRegularExpression supply(QStringLiteral("^/sys/class/power_supply/(BAT|AC)\\w*/(\\w+)$"));
  if (const auto m = supply.match(path); m.hasMatch()) {
    SYSTEM_POWER_STATUS power;
    if (!GetSystemPowerStatus(&power)) return {};
    const QString what = m.captured(2);
    if (m.captured(1) == QLatin1String("AC")) return what == QLatin1String("online") ? QByteArray(power.ACLineStatus == 1 ? "1\n" : "0\n") : QByteArray();
    if (power.BatteryFlag == 255 || (power.BatteryFlag & 128)) return {}; // no battery
    if (what == QLatin1String("capacity")) return QByteArray::number(int(power.BatteryLifePercent)) + '\n';
    if (what == QLatin1String("status")) return power.BatteryFlag & 8 ? "Charging\n" : power.ACLineStatus == 1 ? (power.BatteryLifePercent >= 99 ? "Full\n" : "Not charging\n") : "Discharging\n";
    if (what == QLatin1String("present")) return "1\n";
  }
  return {};
}

} // namespace winakase::qs::plugins
