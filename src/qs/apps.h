#pragma once

// Quickshell's DesktopEntries over what Windows lists as its apps: the Start menu's
// "All apps" (shell:AppsFolder), desktop programs and Store apps alike. Omarchy's dock,
// app grid and menu read it as they would .desktop files.
//
//  - id: a slug of the app's name ("google-chrome"), stable across starts, what the
//    dock pins by.
//  - icon: image://appicon/<id>, drawn by the shell (IShellItemImageFactory).
//  - Launching goes through Explorer (shell:AppsFolder\<app>), so apps start as from
//    the Start menu, with Explorer's environment rather than the shell's.
//  - Windows find their entry by AppUserModelID, else by program file (startupClass is
//    the exe's name, as a window's class names its app on Linux).

#include <QColor>
#include <QHash>
#include <QObject>
#include <QQuickImageProvider>
#include <QStringList>
#include <QTimer>

#include "hyprland.h"

namespace winakase::qs {

class DesktopEntry : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString id MEMBER id CONSTANT)
  Q_PROPERTY(QString name MEMBER name CONSTANT)
  Q_PROPERTY(QString genericName MEMBER genericName CONSTANT)
  Q_PROPERTY(QString comment MEMBER comment CONSTANT)
  Q_PROPERTY(QString icon MEMBER icon CONSTANT)
  Q_PROPERTY(QString startupClass MEMBER startupClass CONSTANT)
  Q_PROPERTY(QString execString MEMBER execString CONSTANT)
  Q_PROPERTY(QStringList command MEMBER command CONSTANT)
  Q_PROPERTY(QStringList keywords MEMBER keywords CONSTANT)
  Q_PROPERTY(QStringList categories MEMBER categories CONSTANT)
  Q_PROPERTY(QString workingDirectory MEMBER workingDirectory CONSTANT)
  Q_PROPERTY(bool runInTerminal MEMBER runInTerminal CONSTANT)
  Q_PROPERTY(bool noDisplay MEMBER noDisplay CONSTANT)
  Q_PROPERTY(QList<QObject*> actions READ actions CONSTANT)
public:
  using QObject::QObject;
  Q_INVOKABLE void execute() const;
  QList<QObject*> actions() const { return {}; }

  QString id, name, genericName, comment, icon, startupClass, execString, workingDirectory;
  QStringList command, keywords, categories;
  bool runInTerminal = false;
  bool noDisplay = false;
  // Windows' own names for it.
  QString parsingName; // under shell:AppsFolder
  QString aumid;       // AppUserModelID, when it has one
  QString target;      // the program a desktop app's shortcut starts
};

class DesktopEntries : public QObject {
  Q_OBJECT
  Q_PROPERTY(winakase::qs::ObjectList* applications READ applications CONSTANT)
public:
  explicit DesktopEntries(const QString& shellJson, QObject* parent = nullptr);
  // The icon set in use, as omarchy-theme-set-icons draws it into `drawn` in the theme's
  // colours, and the names in it that differ from Windows' (windows/icons.txt).
  void setIcons(const QString& drawn, const QString& names);
  ~DesktopEntries() override;
  static DesktopEntries* instance();

  ObjectList* applications() const { return mList; }
  Q_INVOKABLE QObject* byId(const QString& id) const;
  // A window's app id (an AppUserModelID or a program name) to its entry.
  Q_INVOKABLE QObject* heuristicLookup(const QString& name) const;

  void refresh();
  // Follows installs and uninstalls from here on.
  void watch();
  // Something changed: read the list again shortly, and once more later.
  void changed();
  // `gtk-launch <id>.desktop`, as Omarchy's launcher calls it.
  bool launch(const QString& id) const;
  QString parsingNameOf(const QString& id) const;

  // A window's app id: its AppUserModelID, else its program's name.
  static QString appIdOf(HWND hwnd);

private:
  void seedPins();

  QString drawnIcon(const QString& id, const QString& target) const;

  QString mShellJson, mDrawnIcons;
  QHash<QString, QString> mIconNames;
  QStringList mSeen; // what the list was made of, to leave it alone when nothing changed
  QTimer mSoon, mLater;
  HWND mWatcher = nullptr;
  ULONG mRegistration = 0;
  ObjectList* mList;
  QHash<QString, DesktopEntry*> mById;
  QHash<QString, DesktopEntry*> mByAumid;   // lower case
  QHash<QString, DesktopEntry*> mByProgram; // exe name, lower case, no .exe
};

class AppIconProvider : public QQuickImageProvider {
public:
  AppIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
  QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
};

void registerApps(DesktopEntries* entries);

// A sheet of the .svg files in `dir`, the preview of an icon set.
bool drawIconSheet(const QString& dir, const QString& png, const QColor& background);

} // namespace winakase::qs
