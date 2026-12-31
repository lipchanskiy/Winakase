#include "menustate.h"

#include "battery.h"
#include "dictation.h"
#include "arrange.h"
#include "io.h"
#include "screensaver.h"
#include "../input_devices.h"
#include "../webcam.h"
#include "../wm/wm.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

namespace winakase::qs::menustate {
namespace {

QString home() { return nativePath(qEnvironmentVariable("HOME")); }

bool toggled(const QString& name) { return QFileInfo::exists(home() + QStringLiteral("/.local/state/omarchy/toggles/") + name); }

QJsonObject shellConfig() {
  for (const QString& path : {home() + QStringLiteral("/.config/omarchy/shell.json"), nativePath(qEnvironmentVariable("OMARCHY_PATH")) + QStringLiteral("/config/omarchy/shell.json")})
    if (QFile f(path); f.open(QIODevice::ReadOnly) && f.size() > 0) return QJsonDocument::fromJson(f.readAll()).object();
  return {};
}

} // namespace

int test(const QStringList& words) {
  const QString cmd = words.value(0), arg = words.value(1);
  if (cmd == QLatin1String("omarchy-toggle-enabled") && words.size() == 2) return toggled(arg);
  if (cmd == QLatin1String("winakase-screensaver") && arg == QLatin1String("on")) return screensaver::on();
  // Themes and icon sets of the user's that came from a git repository, to update.
  if (cmd == QLatin1String("omarchy-theme-extras") || cmd == QLatin1String("omarchy-icons-extras")) {
    const QDir sets(home() + QStringLiteral("/.config/omarchy/") + (cmd.contains(QLatin1String("icons")) ? QStringLiteral("icons") : QStringLiteral("themes")));
    for (const QFileInfo& set : sets.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
      if (!set.isSymLink() && QFileInfo(set.filePath() + QStringLiteral("/.git")).isDir()) return 1;
    return 0;
  }
  if (cmd == QLatin1String("omarchy-hyprland-toggle-enabled") && arg.startsWith(QLatin1String("internal-monitor-"))) { // Windows keeps these itself
    if (arg == QLatin1String("internal-monitor-mirror")) return !arrange::mirrors().isEmpty();
    int code = 0;
    QByteArray out, err;
    arrange::run(QStringLiteral("omarchy-hyprland-monitor-internal"), {QStringLiteral("status")}, code, out, err);
    return out.trimmed() == "off";
  }
  if (cmd == QLatin1String("omarchy-hyprland-toggle-enabled") && words.size() == 2) return toggled(QStringLiteral("hypr/") + arg + QStringLiteral(".lua"));
  if (cmd == QLatin1String("omarchy-hyprland-animations-off")) return toggled(QStringLiteral("hypr/no-animations.lua"));
  if (cmd == QLatin1String("omarchy-hw-laptop")) return readBattery().present;
  if (cmd == QLatin1String("omarchy-hw-touchpad")) return hasTouchpad();
  if (cmd == QLatin1String("omarchy-hw-webcam")) return hasWebcam();
  if (cmd == QLatin1String("omarchy-hw-touchscreen")) return hasTouchscreen();
  if (cmd == QLatin1String("winakase-input") && words.size() == 3) { // touchpad or touchscreen, on or off
    const bool off = toggled(QStringLiteral("hypr/") + arg + QStringLiteral("-disabled-name"));
    if (words[2] == QLatin1String("off")) return off;
    return !off && (arg == QLatin1String("touchpad") ? hasTouchpad() : hasTouchscreen());
  }
  if (cmd == QLatin1String("winakase-haptics")) {
    Touchpad pad;
    const bool there = pad.read() && pad.feedback;
    return there && (arg.isEmpty() || pad.feedbackIntensity == hapticStrength(arg.toStdWString()));
  }
  return -1;
}

QString consoleStarts() {
  QFile file(home() + QStringLiteral("/.config/omarchy/defaults/qconsole"));
  return file.open(QIODevice::ReadOnly) && file.readAll().trimmed() == "terminal" ? QStringLiteral("terminal") : QStringLiteral("agent");
}

bool value(const QStringList& words, QString* out) {
  const QString cmd = words.value(0), what = words.value(1);
  if (cmd == QLatin1String("omarchy-bar") && words.size() >= 2) {
    const QJsonObject bar = shellConfig().value(QLatin1String("bar")).toObject();
    if (what == QLatin1String("position")) *out = bar.value(what).toString(QStringLiteral("top"));
    else if (what == QLatin1String("background")) {
      const QJsonValue old = bar.value(QLatin1String("transparent"));
      *out = bar.value(what).toString(old.isBool() && !old.toBool() ? QStringLiteral("opaque") : QStringLiteral("none"));
    } else if (what == QLatin1String("get") && words.size() == 4) {
      out->clear();
      for (const QJsonValue& section : bar.value(QLatin1String("layout")).toObject())
        for (const QJsonValue& widget : section.toArray()) {
          const QJsonObject o = widget.toObject();
          if (o.value(QLatin1String("id")).toString() != words[2] || !o.contains(words[3]) || !out->isEmpty()) continue;
          *out = o.value(words[3]).toVariant().toString();
        }
    } else return false;
    return true;
  }
  if (cmd == QLatin1String("omarchy-dock") && words.size() == 2) {
    const QJsonObject dock = shellConfig().value(QLatin1String("dock")).toObject();
    if (what == QLatin1String("position")) *out = dock.value(what).toString(QStringLiteral("bottom"));
    else if (what == QLatin1String("visibility")) *out = dock.value(what).toString(dock.value(QLatin1String("autohide")).toBool() ? QStringLiteral("hidden") : QStringLiteral("first-app"));
    else if (what == QLatin1String("background")) {
      const QJsonValue old = dock.value(QLatin1String("backdrop"));
      *out = dock.value(what).toString(!old.isBool() ? QStringLiteral("auto") : old.toBool() ? QStringLiteral("glassy") : QStringLiteral("none"));
    } else return false;
    return true;
  }
  if (words.size() != 1) return false;
  if (cmd == QLatin1String("omarchy-hyprland-corners"))
    *out = toggled(QStringLiteral("hypr/corners-sharp.lua")) ? QStringLiteral("sharp") : toggled(QStringLiteral("hypr/corners-rounded.lua")) ? QStringLiteral("rounded") : QStringLiteral("theme");
  else if (cmd == QLatin1String("omarchy-hyprland-window-transparency"))
    *out = toggled(QStringLiteral("hypr/window-opaque.lua")) ? QStringLiteral("opaque") : toggled(QStringLiteral("hypr/window-glassy.lua")) ? QStringLiteral("glassy") : QStringLiteral("transparent");
  else if (cmd == QLatin1String("omarchy-hyprland-workspace-layout-default")) {
    auto* wm = wm::WindowManager::instance();
    if (!wm) return false;
    *out = wm->defaultLayout();
  } else if (cmd == QLatin1String("omarchy-default-dictation")) *out = dictation::current();
  else if (cmd == QLatin1String("omarchy-default-qconsole")) *out = consoleStarts();
  else return false;
  return true;
}

int comparison(const QString& term) {
  static const QRegularExpression form(QStringLiteral(R"re(^\[\[\s*"?\$\(([^()]*)\)"?\s*(==|!=)\s*"?([^"\]]*?)"?\s*\]\]$)re"));
  const auto m = form.match(term.trimmed());
  QString now;
  if (!m.hasMatch() || !value(QProcess::splitCommand(m.captured(1)), &now)) return -1;
  return (now == m.captured(3)) == (m.captured(2) == QLatin1String("==")) ? 1 : 0;
}

} // namespace winakase::qs::menustate
