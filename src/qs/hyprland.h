#pragma once

// Quickshell.Hyprland on top of winakase-wm: the same QML API (workspaces, monitors,
// toplevels, dispatch) Omarchy's widgets use against Hyprland.

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantMap>

#include <functional>

#include <windows.h>

namespace winakase::wm {
class WindowManager;
}

namespace winakase::qs {

class ObjectList : public QObject {
  Q_OBJECT
  Q_PROPERTY(QList<QObject*> values READ values NOTIFY valuesChanged)
public:
  using QObject::QObject;
  QList<QObject*> values() const { return mValues; }
  void setValues(const QList<QObject*>& values);
signals:
  void valuesChanged();
private:
  QList<QObject*> mValues;
};

class HyprWorkspace;

class HyprMonitor : public QObject {
  Q_OBJECT
  Q_PROPERTY(int id MEMBER id NOTIFY changed)
  Q_PROPERTY(QString name MEMBER name NOTIFY changed)
  Q_PROPERTY(QString description MEMBER description NOTIFY changed)
  Q_PROPERTY(int x MEMBER x NOTIFY changed)
  Q_PROPERTY(int y MEMBER y NOTIFY changed)
  Q_PROPERTY(int width MEMBER width NOTIFY changed)
  Q_PROPERTY(int height MEMBER height NOTIFY changed)
  Q_PROPERTY(qreal scale MEMBER scale NOTIFY changed)
  Q_PROPERTY(bool focused MEMBER focused NOTIFY changed)
  Q_PROPERTY(QObject* activeWorkspace READ activeWorkspace NOTIFY activeWorkspaceChanged)
  Q_PROPERTY(QVariantMap lastIpcObject READ lastIpcObject NOTIFY changed)
public:
  using QObject::QObject;
  QObject* activeWorkspace() const;
  QVariantMap lastIpcObject() const;
  int id = 0, x = 0, y = 0, width = 0, height = 0;
  QString name, description;
  qreal scale = 1;
  bool focused = false;
  QPointer<HyprWorkspace> active;
signals:
  void changed();
  void activeWorkspaceChanged();
};

class HyprWorkspace : public QObject {
  Q_OBJECT
  Q_PROPERTY(int id MEMBER id CONSTANT)
  Q_PROPERTY(QString name MEMBER name CONSTANT)
  Q_PROPERTY(bool focused MEMBER focused NOTIFY changed)
  Q_PROPERTY(bool active MEMBER active NOTIFY changed)
  Q_PROPERTY(bool urgent MEMBER urgent NOTIFY changed)
  Q_PROPERTY(QObject* monitor READ monitor NOTIFY changed)
  Q_PROPERTY(winakase::qs::ObjectList* toplevels READ toplevels CONSTANT)
  Q_PROPERTY(QVariantMap lastIpcObject READ lastIpcObject NOTIFY changed)
public:
  explicit HyprWorkspace(int id, QObject* parent);
  QObject* monitor() const { return mMonitor; }
  ObjectList* toplevels() const { return mToplevels; }
  QVariantMap lastIpcObject() const;
  Q_INVOKABLE void activate();
  int id;
  QString name;
  bool focused = false, active = false, urgent = false;
  QPointer<HyprMonitor> mMonitor;
signals:
  void changed();
private:
  ObjectList* mToplevels;
};

// Quickshell.Wayland's Toplevel for a window: its app and what can be done to it.
class WaylandToplevel : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString appId MEMBER appId NOTIFY changed)
  Q_PROPERTY(QString title MEMBER title NOTIFY changed)
  Q_PROPERTY(bool activated MEMBER activated NOTIFY changed)
  Q_PROPERTY(bool minimized READ no CONSTANT)
  Q_PROPERTY(bool maximized READ no CONSTANT)
  Q_PROPERTY(bool fullscreen READ no CONSTANT)
  Q_PROPERTY(QObject* parent READ parentToplevel CONSTANT)
public:
  using QObject::QObject;
  Q_INVOKABLE void activate();
  Q_INVOKABLE void close();
  bool no() const { return false; }
  QObject* parentToplevel() const { return nullptr; } // owned windows aren't managed
  HWND hwnd = nullptr;
  QString appId, title;
  bool activated = false;
signals:
  void changed();
};

class HyprToplevel : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString address READ address CONSTANT)
  Q_PROPERTY(QString title MEMBER title NOTIFY changed)
  Q_PROPERTY(bool activated MEMBER activated NOTIFY changed)
  Q_PROPERTY(QObject* workspace READ workspace NOTIFY changed)
  Q_PROPERTY(QObject* monitor READ monitor NOTIFY changed)
  Q_PROPERTY(QVariantMap lastIpcObject READ lastIpcObject NOTIFY changed)
  Q_PROPERTY(QObject* wayland READ wayland CONSTANT)
public:
  using QObject::QObject;
  QString address() const { return QStringLiteral("0x%1").arg(quintptr(hwnd), 0, 16); }
  QObject* workspace() const { return mWorkspace; }
  QObject* monitor() const { return mWorkspace ? mWorkspace->monitor() : nullptr; }
  QVariantMap lastIpcObject() const;
  QObject* wayland() const { return mWayland; }
  WaylandToplevel* mWayland = nullptr;
  HWND hwnd = nullptr;
  QString title, className, processName;
  QString appId; // a terminal's, as the script that opened it named it
  bool activated = false, floating = false, pinned = false;
  int fullscreen = 0;
  QStringList tags;
  QPointer<HyprWorkspace> mWorkspace;
signals:
  void changed();
};

class Hyprland : public QObject {
  Q_OBJECT
  Q_PROPERTY(winakase::qs::ObjectList* workspaces READ workspaces CONSTANT)
  Q_PROPERTY(winakase::qs::ObjectList* monitors READ monitors CONSTANT)
  Q_PROPERTY(winakase::qs::ObjectList* toplevels READ toplevels CONSTANT)
  Q_PROPERTY(QObject* focusedMonitor READ focusedMonitor NOTIFY focusedMonitorChanged)
  Q_PROPERTY(QObject* focusedWorkspace READ focusedWorkspace NOTIFY focusedWorkspaceChanged)
  Q_PROPERTY(QObject* activeToplevel READ activeToplevel NOTIFY activeToplevelChanged)
  Q_PROPERTY(QString requestSocketPath READ empty CONSTANT)
  Q_PROPERTY(QString eventSocketPath READ empty CONSTANT)

public:
  explicit Hyprland(wm::WindowManager* wm, QObject* parent = nullptr);
  static Hyprland* instance();
  // A script opens a terminal with this title: its window goes by the app id.
  void expectTerminal(const QString& appId, const QString& title);

  ObjectList* workspaces() const { return mWorkspaceList; }
  ObjectList* monitors() const { return mMonitorList; }
  ObjectList* toplevels() const { return mToplevelList; }
  QObject* focusedMonitor() const { return mFocusedMonitor; }
  QObject* focusedWorkspace() const { return mFocusedMonitor ? mFocusedMonitor->activeWorkspace() : nullptr; }
  QObject* activeToplevel() const { return mActiveToplevel; }
  QString empty() const { return {}; }

  // Hyprland 0.5x Lua dispatch expressions as Omarchy writes them, plus classic dispatchers.
  Q_INVOKABLE bool dispatch(const QString& request);
  // The action a dispatch request stands for, or an empty function when unsupported.
  std::function<void()> parseDispatch(const QString& request) const;
  Q_INVOKABLE QObject* monitorFor(QObject* screen) const;
  Q_INVOKABLE void refreshMonitors() { sync(); }
  Q_INVOKABLE void refreshWorkspaces() { sync(); }
  Q_INVOKABLE void refreshToplevels() { sync(); }

  // `hyprctl -j <what>` for the command bridge.
  QByteArray json(const QString& what) const;

signals:
  void rawEvent(const QVariant& event);
  void focusedMonitorChanged();
  void focusedWorkspaceChanged();
  void activeToplevelChanged();

private:
  void sync();
  HyprWorkspace* workspaceFor(int id);

  wm::WindowManager* mWm;
  ObjectList* mWorkspaceList;
  ObjectList* mMonitorList;
  ObjectList* mToplevelList;
  QHash<int, HyprWorkspace*> mWorkspaces;
  QHash<QString, HyprMonitor*> mMonitors;
  QHash<HWND, HyprToplevel*> mToplevels;
  QPointer<HyprMonitor> mFocusedMonitor;
  QPointer<HyprToplevel> mActiveToplevel;
};

} // namespace winakase::qs
