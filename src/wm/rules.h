#pragma once

// Hyprland's window rules as Omarchy writes them: o.window("class", { float = true }).
// Winakase's own (windows/hypr/windows.lua: Omarchy's, by the names apps have on Windows),
// then the user's (~/.config/hypr/hyprland.lua, looknfeel.lua). A later rule wins.

#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

namespace winakase::wm {

struct Look {
  int gapsIn = 5, gapsOut = 10, border = 2; // Omarchy's looknfeel.lua, logical pixels
  bool animations = true;
};

struct Ruled {
  QStringList tags;
  std::optional<bool> floating; // false: asked to tile
  bool fullscreen = false, maximize = false, center = false, pin = false, noBorder = false, noFollowMouse = false;
  double opacity = 1, opacityInactive = 1; // "0.985 0.96": with the focus and without
  QStringList size, move;       // two numbers or expressions each, else empty
  QString workspace;            // "5", "special:name"
  bool silent = false;          // the workspace isn't shown for it
  QString idle;                 // "always", "fullscreen", "focus"
};

class Rules {
public:
  // Returns what couldn't be taken, "hyprland.lua, line 12: ...".
  QStringList load(const QStringList& files);
  Ruled match(const QStringList& classes, const QString& title, const QString& path) const;
  const Look& look() const { return mLook; }

  // Hyprland's sizes and places: a number, "50%" of `whole`, or arithmetic on monitor_w,
  // monitor_h, window_w and window_h. Logical pixels.
  static std::optional<int> measure(const QString& text, int whole, QSize monitor, QSize window);

private:
  struct Rule {
    std::optional<QRegularExpression> cls, title, path;
    QString tag;
    QHash<QString, QString> effects;
  };
  QList<Rule> mRules;
  Look mLook;
};

} // namespace winakase::wm
