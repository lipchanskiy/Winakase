#pragma once

// The first start: what changes and how to leave, before anything changes.

#include <QObject>
#include <QString>

namespace winakase {

class Welcome : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool needsGit MEMBER needsGit CONSTANT)
  Q_PROPERTY(bool installed MEMBER installed CONSTANT)
  Q_PROPERTY(QString mark MEMBER mark CONSTANT)
  Q_PROPERTY(QString font MEMBER font CONSTANT)
  Q_PROPERTY(bool git MEMBER git NOTIFY changed)
  Q_PROPERTY(bool wallpapers MEMBER wallpapers NOTIFY changed)
  Q_PROPERTY(bool signIn MEMBER signIn NOTIFY changed)
  Q_PROPERTY(bool updates MEMBER updates NOTIFY changed)

public:
  bool needsGit = false, installed = false, git = true, wallpapers = true, signIn = true, updates = true;
  QString mark, font;
  Q_INVOKABLE void start() { emit done(true); }
  Q_INVOKABLE void leave() { emit done(false); }

signals:
  void changed();
  void done(bool start);
};

// True to go on: at once for someone who has started it before. What was chosen is done
// once the shell is up.
bool welcome();

// Looks for a new version of Winakase once a day (winakase-release.ps1).
void followReleases();

} // namespace winakase
