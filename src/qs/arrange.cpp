#include <windows.h>

#include "arrange.h"

#include "commands.h"
#include "hyprland.h"

#include <QGuiApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QScreen>

#include "wm/wm.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace winakase::qs::arrange {
namespace {

struct Config {
  std::vector<DISPLAYCONFIG_PATH_INFO> paths;
  std::vector<DISPLAYCONFIG_MODE_INFO> modes;
};

Config config(UINT32 which = QDC_ONLY_ACTIVE_PATHS) {
  Config c;
  LONG result = ERROR_INSUFFICIENT_BUFFER;
  for (int attempt = 0; attempt < 3 && result == ERROR_INSUFFICIENT_BUFFER; attempt++) {
    UINT32 paths = 0, modes = 0;
    if (GetDisplayConfigBufferSizes(which, &paths, &modes) != ERROR_SUCCESS) return {};
    c.paths.resize(paths);
    c.modes.resize(modes);
    result = QueryDisplayConfig(which, &paths, c.paths.data(), &modes, c.modes.data(), nullptr);
    c.paths.resize(paths);
    c.modes.resize(modes);
  }
  return result == ERROR_SUCCESS ? c : Config{};
}

bool isInternal(const DISPLAYCONFIG_PATH_INFO& path) {
  const auto how = path.targetInfo.outputTechnology;
  return how == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL || how == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
         how == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED || how == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS;
}

QString screenOf(const DISPLAYCONFIG_PATH_INFO& path) {
  DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
  source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path.sourceInfo.adapterId, path.sourceInfo.id};
  if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) return {};
  return QString::fromWCharArray(source.viewGdiDeviceName).section(QLatin1Char('\\'), -1);
}

QString titleOf(const DISPLAYCONFIG_PATH_INFO& path) {
  DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
  target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id};
  if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS) return {};
  return QString::fromWCharArray(target.monitorFriendlyDeviceName).trimmed();
}

std::wstring device(const QString& screen) { return L"\\\\.\\" + screen.toStdWString(); }

DEVMODEW current(const QString& screen) {
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  EnumDisplaySettingsW(device(screen).c_str(), ENUM_CURRENT_SETTINGS, &mode);
  return mode;
}

// A screen's modes as it stands unturned, the fastest of a size first.
struct Mode {
  int width, height, rate;
};
QList<Mode> modesOf(const QString& screen) {
  QList<Mode> modes;
  const std::wstring name = device(screen);
  const bool turned = current(screen).dmDisplayOrientation % 2;
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  for (DWORD i = 0; EnumDisplaySettingsW(name.c_str(), i, &mode); i++) {
    if (mode.dmBitsPerPel != 32 || (mode.dmDisplayFlags & DM_INTERLACED) || mode.dmPelsWidth < 800 || mode.dmPelsHeight < 600) continue;
    Mode m{int(mode.dmPelsWidth), int(mode.dmPelsHeight), int(mode.dmDisplayFrequency)};
    if (turned) std::swap(m.width, m.height);
    if (std::none_of(modes.cbegin(), modes.cend(), [&](const Mode& o) { return o.width == m.width && o.height == m.height && o.rate == m.rate; })) modes << m;
  }
  std::sort(modes.begin(), modes.end(), [](const Mode& a, const Mode& b) {
    return a.width != b.width ? a.width > b.width : a.height != b.height ? a.height > b.height : a.rate > b.rate;
  });
  return modes;
}

// ---------------------------------------------------------------- scale

// Windows has no documented call for a screen's scale. These two requests are what its own
// Settings use, and have been the same since Windows 10: steps from the recommended scale.
struct ScaleGet {
  DISPLAYCONFIG_DEVICE_INFO_HEADER header;
  INT32 lowest, now, highest;
};
struct ScaleSet {
  DISPLAYCONFIG_DEVICE_INFO_HEADER header;
  INT32 step;
};
constexpr int kGetScale = -3, kSetScale = -4;
constexpr double kScales[] = {1, 1.25, 1.5, 1.75, 2, 2.25, 2.5, 3, 3.5, 4, 4.5, 5};

struct Scales {
  DISPLAYCONFIG_PATH_INFO path{};
  int recommended = -1, now = -1, highest = -1; // places in kScales
  bool ok() const { return now >= 0; }
};

Scales scalesOf(const QString& screen) {
  for (const auto& path : config().paths) {
    if (screenOf(path) != screen) continue;
    ScaleGet get{};
    get.header = {DISPLAYCONFIG_DEVICE_INFO_TYPE(kGetScale), sizeof(get), path.sourceInfo.adapterId, path.sourceInfo.id};
    if (DisplayConfigGetDeviceInfo(&get.header) != ERROR_SUCCESS) return {};
    Scales s;
    s.path = path;
    s.recommended = -get.lowest;
    s.now = s.recommended + qBound(get.lowest, get.now, get.highest);
    s.highest = s.recommended + get.highest;
    if (s.recommended < 0 || s.highest >= int(std::size(kScales))) return {};
    return s;
  }
  return {};
}

int nearestScale(double scale, int highest) {
  int best = 0;
  for (int i = 1; i <= highest; i++)
    if (std::abs(kScales[i] - scale) < std::abs(kScales[best] - scale)) best = i;
  return best;
}

bool setScale(const QString& screen, int index) {
  const Scales s = scalesOf(screen);
  if (!s.ok()) return false;
  index = qBound(0, index, s.highest);
  if (index == s.now) return true;
  ScaleSet set{};
  set.header = {DISPLAYCONFIG_DEVICE_INFO_TYPE(kSetScale), sizeof(set), s.path.sourceInfo.adapterId, s.path.sourceInfo.id};
  set.step = index - s.recommended;
  return DisplayConfigSetDeviceInfo(&set.header) == ERROR_SUCCESS;
}

// ---------------------------------------------------------------- the screens there are

struct Placed {
  QString name;
  QRect physical;
  double scale; // as the panel knows it
  QSize logical() const { return {qRound(physical.width() / scale), qRound(physical.height() / scale)}; }
};

QList<Placed> placed() {
  QList<Placed> all;
  auto* hyprland = Hyprland::instance();
  if (!hyprland) return all;
  for (const QJsonValue& value : QJsonDocument::fromJson(hyprland->json(QStringLiteral("monitors"))).array()) {
    const QJsonObject m = value.toObject();
    all << Placed{m.value(QStringLiteral("name")).toString(),
                  QRect(m.value(QStringLiteral("x")).toInt(), m.value(QStringLiteral("y")).toInt(), m.value(QStringLiteral("width")).toInt(),
                        m.value(QStringLiteral("height")).toInt()),
                  panelScale(m.value(QStringLiteral("scale")).toDouble(1), m.value(QStringLiteral("width")).toInt(), m.value(QStringLiteral("height")).toInt())};
  }
  return all;
}

void tell(const char* key) {
  launchDetached({QStringLiteral("bash"), QStringLiteral("-c"),
                  QStringLiteral("omarchy-notification-send -g \"$1\" \"$(omarchy-i18n \"$2\")\""), QStringLiteral("bash"), QString(QChar(0xDB80)) + QChar(0xDF79),
                  QString::fromLatin1(key)});
}

LONG apply(Config& c) {
  return SetDisplayConfig(UINT32(c.paths.size()), c.paths.data(), UINT32(c.modes.size()), c.modes.data(),
                          SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES);
}

DISPLAYCONFIG_SOURCE_MODE* sourceMode(Config& c, const DISPLAYCONFIG_PATH_INFO& path) {
  const UINT32 i = path.sourceInfo.modeInfoIdx;
  return i < c.modes.size() && c.modes[i].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE ? &c.modes[i].sourceMode : nullptr;
}

LONG change(const QString& screen, DEVMODEW mode) {
  const std::wstring name = device(screen);
  LONG result = ChangeDisplaySettingsExW(name.c_str(), &mode, nullptr, CDS_TEST, nullptr);
  if (result == DISP_CHANGE_SUCCESSFUL) result = ChangeDisplaySettingsExW(name.c_str(), &mode, nullptr, CDS_UPDATEREGISTRY, nullptr);
  return result;
}

} // namespace

QList<QRect> carry(const QList<QRect>& from, const QList<QSize>& to) {
  QList<QRect> result(from.size());
  if (from.isEmpty() || to.size() != from.size()) return {};
  QSet<int> done{0};
  result[0] = QRect(from[0].topLeft(), to[0]);
  // The gap between two, and which way it is; below 0 along an axis means they are side by side on it.
  const auto gaps = [&](const QRect& a, const QRect& b) {
    return QPoint(qMax(b.left() - a.right() - 1, a.left() - b.right() - 1), qMax(b.top() - a.bottom() - 1, a.top() - b.bottom() - 1));
  };
  while (done.size() < from.size()) {
    int anchor = -1, next = -1;
    qint64 best = 0;
    for (const int p : std::as_const(done)) {
      for (int u = 0; u < from.size(); u++) {
        if (done.contains(u)) continue;
        const QPoint g = gaps(from[p], from[u]);
        // The nearest first, and of those that touch the one with the longest common edge.
        const qint64 away = qint64(qMax(0, g.x())) + qMax(0, g.y());
        const qint64 cost = away ? away << 20 : qMin<qint64>(0, qMax(g.x(), g.y()) == g.x() ? g.y() : g.x());
        if (anchor < 0 || cost < best || (cost == best && (u < next || (u == next && p < anchor)))) {
          anchor = p;
          next = u;
          best = cost;
        }
      }
    }
    const QRect a = from[anchor], b = from[next], A = result[anchor];
    const QSize size = to[next];
    const QPoint g = gaps(a, b);
    // Along the common edge: ends that were level stay level, else the same part of it.
    const auto along = [](int aStart, int aLength, int bStart, int bLength, int newStart, int newLength, int length) {
      int at;
      if (bStart == aStart) at = newStart;
      else if (bStart + bLength == aStart + aLength) at = newStart + newLength - length;
      else at = newStart + qRound(double(bStart - aStart) * (bStart < aStart ? double(length) / bLength : double(newLength) / aLength));
      return qBound(newStart - length + 1, at, newStart + newLength - 1);
    };
    QPoint at;
    if (g.x() >= g.y()) {
      at.setX(b.left() > a.left() ? A.left() + A.width() : A.left() - size.width());
      at.setY(along(a.top(), a.height(), b.top(), b.height(), A.top(), A.height(), size.height()));
    } else {
      at.setY(b.top() > a.top() ? A.top() + A.height() : A.top() - size.height());
      at.setX(along(a.left(), a.width(), b.left(), b.width(), A.left(), A.width(), size.width()));
    }
    result[next] = QRect(at, size);
    done.insert(next);
  }
  return result;
}

double panelScale(double scale, int width, int height) {
  const int now = nearestScale(scale, int(std::size(kScales)) - 1);
  if (std::abs(kScales[now] - scale) > 0.01 || width <= 0 || height <= 0) return scale; // a custom one
  for (const double preset : {1.0, 1.25, 1.6, 2.0, 3.0, 4.0}) {
    if (nearestScale(preset, int(std::size(kScales)) - 1) != now) continue;
    // Model.js: Hyprland's scales divide the mode into whole pixels, in 1/120 steps.
    const int divisor = std::gcd(width * 120, height * 120);
    int units = std::min(int(std::lround(preset * 120)), divisor);
    while (divisor % units) units++;
    return units / 120.0;
  }
  return scale;
}

QJsonObject describe(const QString& screen) {
  QJsonObject o;
  const DEVMODEW mode = current(screen);
  const bool turned = mode.dmDisplayOrientation % 2;
  QJsonArray modes;
  const bool remote = GetSystemMetrics(SM_REMOTESESSION); // its window decides
  if (!remote)
    for (const Mode& m : modesOf(screen)) modes << QStringLiteral("%1x%2@%3.00Hz").arg(m.width).arg(m.height).arg(m.rate);
  QString model;
  for (const auto& path : config().paths) {
    if (screenOf(path) != screen) continue;
    model = isInternal(path) ? QStringLiteral("Built-in Display") : titleOf(path);
    break;
  }
  QSizeF size(0, 0);
  for (const QScreen* s : QGuiApplication::screens())
    if (wm::screenName(s) == screen && !remote) size = s->physicalSize();
  if (turned) size.transpose();
  o.insert(QStringLiteral("make"), QString());
  o.insert(QStringLiteral("model"), model);
  o.insert(QStringLiteral("physicalWidth"), qRound(size.width()));
  o.insert(QStringLiteral("physicalHeight"), qRound(size.height()));
  o.insert(QStringLiteral("refreshRate"), int(mode.dmDisplayFrequency));
  o.insert(QStringLiteral("transform"), int(mode.dmDisplayOrientation));
  o.insert(QStringLiteral("availableModes"), modes);
  o.insert(QStringLiteral("mirrorOf"), QStringLiteral("none"));
  o.insert(QStringLiteral("disabled"), false);
  return o;
}

QList<QJsonObject> mirrors() {
  QList<QJsonObject> all;
  const Config c = config();
  QHash<QString, bool> first; // screen -> its first monitor is the built-in one
  std::vector<DISPLAYCONFIG_PATH_INFO> paths = c.paths;
  std::stable_sort(paths.begin(), paths.end(), [](const auto& a, const auto& b) { return isInternal(a) > isInternal(b); });
  for (const auto& path : paths) {
    const QString screen = screenOf(path);
    if (screen.isEmpty()) continue;
    if (!first.contains(screen)) {
      first.insert(screen, true);
      continue;
    }
    all << QJsonObject{{QStringLiteral("name"), QStringLiteral("%1-%2").arg(screen).arg(path.targetInfo.id & 0xffff)},
                       {QStringLiteral("model"), titleOf(path)},
                       {QStringLiteral("mirrorOf"), screen}};
  }
  return all;
}

bool run(const QString& name, const QStringList& arguments, int& exitCode, QByteArray& out, QByteArray& err) {
  const QString prefix = QStringLiteral("omarchy-hyprland-monitor-");
  const bool hardware = name == QLatin1String("omarchy-hw-external-monitors");
  const QString what = hardware ? QStringLiteral("connected") : name.startsWith(prefix) ? name.mid(prefix.size()) : QString();
  static const QSet<QString> known{QStringLiteral("connected"), QStringLiteral("scaling"), QStringLiteral("resolution"), QStringLiteral("rotate"),
                                   QStringLiteral("layout"), QStringLiteral("internal-mirror"), QStringLiteral("internal"), QStringLiteral("laptop"),
                                   QStringLiteral("external-active")};
  if (!known.contains(what)) return false;
  exitCode = 0;
  const auto fail = [&](const QString& why, int code = 1) {
    err = (name + QStringLiteral(": ") + why + QLatin1Char('\n')).toUtf8();
    exitCode = code;
    return true;
  };

  QString internal;
  bool internalOn = false, externalOn = false;
  const bool session = GetSystemMetrics(SM_REMOTESESSION); // its one "monitor" is a window elsewhere
  const Config active = session ? Config{} : config();
  for (const auto& path : active.paths) {
    if (isInternal(path)) {
      internal = screenOf(path);
      internalOn = true;
    } else {
      externalOn = true;
    }
  }
  if (what == QLatin1String("external-active")) {
    exitCode = externalOn ? 0 : 1;
    return true;
  }
  bool internalThere = internalOn, externalThere = externalOn;
  if (!session && (!internalThere || !externalThere)) {
    for (const auto& path : config(QDC_ALL_PATHS).paths)
      if (path.targetInfo.targetAvailable) (isInternal(path) ? internalThere : externalThere) = true;
  }
  if (what == QLatin1String("connected")) {
    exitCode = externalThere ? 0 : 1;
    return true;
  }
  if (what == QLatin1String("laptop")) {
    if (internalThere) out = (internal.isEmpty() ? QStringLiteral("internal") : internal).toUtf8() + '\n';
    return true;
  }

  // In a remote session the screen is the window it is shown in.
  const auto remote = [&] {
    if (!session) return false;
    launchDetached({QStringLiteral("omarchy-notification-send"), QString::fromUtf8("The remote session decides"),
                    QStringLiteral("Its screens are set where you connect from.")});
    fail(QStringLiteral("a remote session's screens are set where you connect from"));
    return true;
  };

  if (what == QLatin1String("internal-mirror") || what == QLatin1String("internal")) {
    const bool mirror = what == QLatin1String("internal-mirror");
    const QString verb = arguments.value(0);
    if (verb == QLatin1String("status")) { // for the menu: is the built-in one there but dark?
      out = internalThere && !internalOn ? "off\n" : "on\n";
      return true;
    }
    if (verb == QLatin1String("recover")) return true; // Windows does, when the last external one goes
    if (verb != QLatin1String("on") && verb != QLatin1String("off") && verb != QLatin1String("toggle"))
      return fail(QStringLiteral("usage: %1 on|off|toggle|recover").arg(name), 2);
    const bool now = mirror ? !mirrors().isEmpty() : internalOn;
    const bool want = verb == QLatin1String("toggle") ? !now : verb == QLatin1String("on");
    if (want == now) return true;
    if (remote()) return true;
    LONG result = ERROR_SUCCESS;
    if (mirror && want) {
      if (!externalThere) return tell("monitor.noExternalForMirror"), fail(QStringLiteral("no external display"));
      if (!internalThere) return tell("monitor.noLaptopToMirror"), fail(QStringLiteral("no built-in display"));
      result = SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_TOPOLOGY_CLONE);
    } else if (mirror || want) {
      if (!mirror && !internalThere) return tell("monitor.noLaptopDisplay"), fail(QStringLiteral("no built-in display"));
      result = SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_TOPOLOGY_EXTEND);
    } else {
      if (!externalOn) return tell("monitor.onlyDisplay"), fail(QStringLiteral("it is the only display"));
      // All but the built-in one, the first of them at 0,0: that is the main one.
      Config rest = active;
      std::erase_if(rest.paths, [](const auto& path) { return isInternal(path); });
      POINTL origin{};
      bool main = false;
      for (const auto& path : rest.paths)
        if (const auto* m = sourceMode(rest, path); m && !main) {
          if (!m->position.x && !m->position.y) main = true, origin = {};
          else if (&path == &rest.paths.front()) origin = m->position;
        }
      QSet<UINT32> moved;
      for (const auto& path : rest.paths)
        if (auto* m = sourceMode(rest, path); m && !moved.contains(path.sourceInfo.modeInfoIdx)) {
          moved.insert(path.sourceInfo.modeInfoIdx);
          m->position.x -= origin.x;
          m->position.y -= origin.y;
        }
      result = apply(rest);
    }
    if (result != ERROR_SUCCESS) return fail(QStringLiteral("Windows refused (%1)").arg(result));
    if (!mirror) tell(want ? "monitor.laptopEnabled" : "monitor.laptopDisabled");
    return true;
  }

  const QList<Placed> screens = placed();
  if (what == QLatin1String("layout")) {
    static const QRegularExpression form(QStringLiteral(R"(^([A-Za-z0-9._-]+)=(-?\d+)x(-?\d+)$)"));
    QHash<QString, QPoint> asked;
    for (const QString& argument : arguments) {
      const auto m = form.match(argument);
      if (!m.hasMatch()) return fail(QStringLiteral("usage: %1 NAME=XxY [NAME=XxY...]").arg(name), 2);
      asked.insert(m.captured(1), QPoint(m.captured(2).toInt(), m.captured(3).toInt()));
    }
    QList<QRect> logical, physical;
    QList<QSize> logicalSizes, sizes;
    for (const Placed& s : screens) {
      physical << s.physical;
      logicalSizes << s.logical();
      sizes << s.physical.size();
    }
    logical = carry(physical, logicalSizes);
    for (int i = 0; i < screens.size(); i++)
      if (asked.contains(screens[i].name)) logical[i].moveTo(asked.take(screens[i].name));
    if (asked.size()) return fail(QStringLiteral("no such monitor: %1").arg(asked.constBegin().key()));
    if (screens.size() < 2) return true;
    if (remote()) return true;
    const QList<QRect> to = carry(logical, sizes);
    Config c = active;
    // Windows' main screen is the one at 0,0, and stays it.
    QPoint origin;
    for (int i = 0; i < screens.size(); i++)
      if (screens[i].physical.topLeft().isNull()) origin = to[i].topLeft();
    for (const auto& path : c.paths) {
      const QString screen = screenOf(path);
      const auto at = std::find_if(screens.cbegin(), screens.cend(), [&](const Placed& s) { return s.name == screen; });
      auto* mode = sourceMode(c, path);
      if (at == screens.cend() || !mode) continue;
      const QPoint p = to[at - screens.cbegin()].topLeft() - origin;
      mode->position = {p.x(), p.y()};
    }
    if (const LONG result = apply(c); result != ERROR_SUCCESS) return fail(QStringLiteral("Windows refused (%1)").arg(result));
    return true;
  }

  QStringList rest = arguments;
  QString screen;
  if (rest.value(0) == QLatin1String("--monitor")) {
    screen = rest.value(1);
    rest = rest.mid(2);
    if (std::none_of(screens.cbegin(), screens.cend(), [&](const Placed& s) { return s.name == screen; })) return fail(QStringLiteral("no such monitor: %1").arg(screen));
  } else if (auto* hyprland = Hyprland::instance()) {
    for (const QJsonValue& m : QJsonDocument::fromJson(hyprland->json(QStringLiteral("monitors"))).array())
      if (m[QStringLiteral("focused")].toBool()) screen = m[QStringLiteral("name")].toString();
  }
  if (screen.isEmpty()) return fail(QStringLiteral("no monitor"));
  const QString wanted = rest.value(0);
  DEVMODEW mode = current(screen);
  const bool turned = mode.dmDisplayOrientation % 2;
  const Scales scale = scalesOf(screen);

  if (what == QLatin1String("scaling")) {
    double shown = 1;
    for (const Placed& s : screens)
      if (s.name == screen) shown = s.scale;
    if (wanted.isEmpty()) {
      out = QByteArray::number(scale.ok() && !session ? kScales[scale.now] : shown) + '\n';
      return true;
    }
    bool number = false;
    const double to = wanted.toDouble(&number);
    const bool up = wanted == QLatin1String("up"), down = wanted == QLatin1String("down");
    if (!up && !down && !(number && to >= 1 && to <= 5)) return fail(QStringLiteral("usage: %1 [--monitor NAME] [up|down|SCALE]").arg(name), 2);
    if (remote()) return true;
    if (!scale.ok()) return fail(QStringLiteral("Windows doesn't say what scales %1 has").arg(screen));
    if (!setScale(screen, up ? scale.now + 1 : down ? scale.now - 1 : nearestScale(to, scale.highest))) return fail(QStringLiteral("Windows refused"));
    return true;
  }

  if (what == QLatin1String("rotate")) {
    if (wanted.isEmpty()) {
      out = QByteArray::number(int(mode.dmDisplayOrientation) * 90) + '\n';
      return true;
    }
    const int index = QStringList{QStringLiteral("0"), QStringLiteral("90"), QStringLiteral("180"), QStringLiteral("270")}.indexOf(wanted);
    if (index < 0) return fail(QStringLiteral("usage: %1 [--monitor NAME] [0|90|180|270]").arg(name), 2);
    if (remote()) return true;
    if (index % 2 != int(turned)) std::swap(mode.dmPelsWidth, mode.dmPelsHeight);
    mode.dmDisplayOrientation = DWORD(index);
    mode.dmFields = DM_DISPLAYORIENTATION | DM_PELSWIDTH | DM_PELSHEIGHT;
  } else { // resolution
    if (wanted.isEmpty()) {
      out = QStringLiteral("%1x%2\n").arg(turned ? mode.dmPelsHeight : mode.dmPelsWidth).arg(turned ? mode.dmPelsWidth : mode.dmPelsHeight).toUtf8();
      return true;
    }
    static const QRegularExpression form(QStringLiteral(R"(^(\d+)x(\d+)(?:@([\d.]+))?$)"));
    const auto m = form.match(wanted);
    if (!m.hasMatch()) return fail(QStringLiteral("usage: %1 [--monitor NAME] [WIDTHxHEIGHT[@RATE]]").arg(name), 2);
    if (remote()) return true;
    const int rate = qRound(m.captured(3).toDouble());
    const auto modes = modesOf(screen);
    const auto found = std::find_if(modes.cbegin(), modes.cend(), [&](const Mode& o) {
      return o.width == m.captured(1).toInt() && o.height == m.captured(2).toInt() && (!rate || o.rate == rate);
    });
    if (found == modes.cend()) return fail(QStringLiteral("%1 does not support %2").arg(screen, wanted));
    mode.dmPelsWidth = DWORD(turned ? found->height : found->width);
    mode.dmPelsHeight = DWORD(turned ? found->width : found->height);
    mode.dmDisplayFrequency = DWORD(found->rate);
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
  }
  if (const LONG result = change(screen, mode); result != DISP_CHANGE_SUCCESSFUL) return fail(QStringLiteral("Windows refused (%1)").arg(result));
  // Windows takes the scale it recommends for the new mode; here it stays.
  if (const Scales after = scalesOf(screen); scale.ok() && after.ok()) setScale(screen, nearestScale(kScales[scale.now], after.highest));
  return true;
}

} // namespace winakase::qs::arrange
