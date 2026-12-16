#pragma once

// Quickshell.Services.SystemTray on Windows. The shell's bar replaces the taskbar, so it
// has to receive the notification-area icons the taskbar would: apps send them with
// Shell_NotifyIcon, which finds the first "Shell_TrayWnd" window and sends it
// WM_COPYDATA. We put a window of that class ahead of Explorer's, read every message and
// forward it to Explorer's, so Explorer's tray stays complete for after the shell; then
// broadcast "TaskbarCreated", which makes every app add its icons again.

#include "hyprland.h" // ObjectList

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QTimer>

#include <windows.h>

namespace winakase::qs {

class TrayStatus : public QObject {
  Q_OBJECT
public:
  enum Enum { Passive = 0, Active = 1, NeedsAttention = 2 };
  Q_ENUM(Enum)
};

class TrayCategory : public QObject {
  Q_OBJECT
public:
  enum Enum { ApplicationStatus = 0, SystemServices = 1, Hardware = 2 };
  Q_ENUM(Enum)
};

class SystemTray;

class SystemTrayItem : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString id MEMBER mId NOTIFY changed)
  Q_PROPERTY(QString title MEMBER mTitle NOTIFY changed)
  Q_PROPERTY(QString tooltipTitle MEMBER mTip NOTIFY changed)
  Q_PROPERTY(QString tooltipDescription READ empty CONSTANT)
  Q_PROPERTY(QString icon MEMBER mIcon NOTIFY changed)
  Q_PROPERTY(int status MEMBER mStatus NOTIFY changed)
  Q_PROPERTY(int category READ category CONSTANT)
  Q_PROPERTY(bool onlyMenu READ no CONSTANT)
  Q_PROPERTY(bool hasMenu READ yes CONSTANT) // the app draws its own: see display()
  Q_PROPERTY(QObject* menu READ none CONSTANT)
public:
  explicit SystemTrayItem(QObject* parent) : QObject(parent) {}
  Q_INVOKABLE void activate();
  Q_INVOKABLE void secondaryActivate();
  Q_INVOKABLE void scroll(int delta, bool horizontal) { Q_UNUSED(delta) Q_UNUSED(horizontal) }
  Q_INVOKABLE void display(QObject* window, int x, int y);

  QString empty() const { return {}; }
  int category() const { return TrayCategory::ApplicationStatus; }
  bool no() const { return false; }
  bool yes() const { return true; }
  QObject* none() const { return nullptr; }

  // From the app's messages.
  HWND owner = nullptr;
  UINT uid = 0;
  UINT callback = 0;
  UINT version = 0;
  QString key; // "{guid}" or "<hwnd>:<uid>"
  QString mId, mTitle, mTip, mIcon;
  int mStatus = TrayStatus::Active;
  int serial = 0;
  QPointer<QObject> balloon; // its notification on screen

signals:
  void changed();

private:
  void click(UINT down, UINT up, UINT after);
public:
  void tell(UINT what); // a balloon event (NIN_BALLOON*), as Explorer sends it
};

class SystemTray : public QObject {
  Q_OBJECT
  Q_PROPERTY(QObject* items READ items CONSTANT)
public:
  explicit SystemTray(QObject* parent = nullptr);
  ~SystemTray() override;
  void start();
  QObject* items() { return &mItems; }

  static QImage image(int serial);
  LRESULT handle(UINT msg, WPARAM wParam, LPARAM lParam);

private:
  void notify(DWORD message, const void* data, size_t size);
  void showBalloon(SystemTrayItem* item, const void* nid);
  void publish();
  void prune();
  void keepFirst();

  HWND mHwnd = nullptr;
  ObjectList mItems;
  QList<SystemTrayItem*> mList;
  QTimer mTimer;
};

// An image served as image://qsimage/<serial>/0 (tray icons, notification pictures).
int registerTrayImage(const QImage& image);

class TrayImageProvider : public QQuickImageProvider {
public:
  TrayImageProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
  QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
};

// Explorer's own taskbar window, past ours.
HWND explorerTray();

} // namespace winakase::qs
