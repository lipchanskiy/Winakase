#pragma once

// Quickshell.Services.Notifications on Windows: the NotificationServer Omarchy's
// notification plugin creates, fed by the shell (tray balloons today).

#include "hyprland.h" // ObjectList

#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <functional>

namespace winakase::qs {

class NotificationAction : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString identifier MEMBER identifier CONSTANT)
  Q_PROPERTY(QString text MEMBER text CONSTANT)
public:
  NotificationAction(QString id, QString label, std::function<void()> run, QObject* parent)
      : QObject(parent), identifier(std::move(id)), text(std::move(label)), mRun(std::move(run)) {}
  Q_INVOKABLE void invoke();
  QString identifier, text;
private:
  std::function<void()> mRun;
};

class Notification : public QObject {
  Q_OBJECT
  Q_PROPERTY(int id MEMBER id CONSTANT)
  Q_PROPERTY(bool tracked READ tracked WRITE setTracked NOTIFY trackedChanged)
  Q_PROPERTY(QString appName MEMBER appName NOTIFY appNameChanged)
  Q_PROPERTY(QString appIcon MEMBER appIcon NOTIFY appIconChanged)
  Q_PROPERTY(QString desktopEntry MEMBER desktopEntry CONSTANT)
  Q_PROPERTY(QString summary MEMBER summary NOTIFY summaryChanged)
  Q_PROPERTY(QString body MEMBER body NOTIFY bodyChanged)
  Q_PROPERTY(QString image MEMBER image NOTIFY imageChanged)
  Q_PROPERTY(int urgency MEMBER urgency NOTIFY urgencyChanged)
  Q_PROPERTY(qreal expireTimeout MEMBER expireTimeout NOTIFY expireTimeoutChanged)
  Q_PROPERTY(QVariantMap hints MEMBER hints NOTIFY hintsChanged)
  Q_PROPERTY(QList<QObject*> actions MEMBER actions NOTIFY actionsChanged)
  Q_PROPERTY(bool transient MEMBER transient NOTIFY hintsChanged)
  Q_PROPERTY(bool resident READ no CONSTANT)
  Q_PROPERTY(bool lastGeneration READ no CONSTANT)
  Q_PROPERTY(bool hasActionIcons READ no CONSTANT)
  Q_PROPERTY(bool hasInlineReply READ no CONSTANT)
public:
  using QObject::QObject;
  bool tracked() const { return mTracked; }
  void setTracked(bool tracked);
  bool no() const { return false; }
  Q_INVOKABLE void dismiss() { finish(2); }
  Q_INVOKABLE void expire() { finish(1); }

  int id = 0;
  QString appName, appIcon, desktopEntry, summary, body, image;
  int urgency = 1; // NotificationUrgency.Normal
  qreal expireTimeout = -1;
  QVariantMap hints;
  bool transient = false;
  QList<QObject*> actions;
  std::function<void(int reason)> onClosed; // 1 expired, 2 dismissed, 3 by the sender

signals:
  void trackedChanged();
  void appNameChanged();
  void appIconChanged();
  void summaryChanged();
  void bodyChanged();
  void imageChanged();
  void urgencyChanged();
  void expireTimeoutChanged();
  void hintsChanged();
  void actionsChanged();
  void closed(int reason);

public:
  void finish(int reason);
private:
  bool mTracked = false;
  bool mDone = false;
};

class NotificationServer : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool keepOnReload MEMBER keepOnReload)
  Q_PROPERTY(bool actionsSupported MEMBER flag)
  Q_PROPERTY(bool actionIconsSupported MEMBER flag)
  Q_PROPERTY(bool bodySupported MEMBER flag)
  Q_PROPERTY(bool bodyMarkupSupported MEMBER flag)
  Q_PROPERTY(bool bodyHyperlinksSupported MEMBER flag)
  Q_PROPERTY(bool bodyImagesSupported MEMBER flag)
  Q_PROPERTY(bool imageSupported MEMBER flag)
  Q_PROPERTY(bool inlineReplySupported MEMBER flag)
  Q_PROPERTY(bool persistenceSupported MEMBER flag)
  Q_PROPERTY(QVariantList extraHints MEMBER extraHints)
  Q_PROPERTY(QObject* trackedNotifications READ tracked CONSTANT)
public:
  explicit NotificationServer(QObject* parent = nullptr);
  ~NotificationServer() override;
  QObject* tracked() { return &mTracked; }

  // From the shell: shown by every server (Omarchy runs one). The object is deleted
  // unless a server's handler tracks it.
  static void post(Notification* notification);
  // org.freedesktop.Notifications.Notify, with the arguments busctl takes for it
  // (windows/tools-bin/busctl): app, replaced id, icon, summary, body, the number of
  // actions (0), the number of hints, each as name, type and value, and the timeout.
  // The notification's id, or 0 with the reason in `error`.
  static int notify(const QStringList& arguments, QString& error);

  bool keepOnReload = true;
  bool flag = false;
  QVariantList extraHints;

signals:
  void notification(winakase::qs::Notification* notification);

public:
  Q_INVOKABLE void refreshTracked();

private:
  ObjectList mTracked;
};

} // namespace winakase::qs
