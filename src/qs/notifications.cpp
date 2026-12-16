#include "notifications.h"

#include <QTimer>

namespace winakase::qs {
namespace {
QList<QPointer<NotificationServer>> gServers;
QList<QPointer<Notification>> gLive;
} // namespace

void NotificationAction::invoke() {
  qInfo("notifications: action %s", qPrintable(identifier));
  if (mRun) mRun();
  // As the freedesktop spec has it: an invoked action closes a non-resident notification.
  if (auto* n = qobject_cast<Notification*>(parent())) n->finish(2);
}

void Notification::setTracked(bool tracked) {
  if (tracked == mTracked) return;
  mTracked = tracked;
  emit trackedChanged();
  if (!tracked) finish(2);
}

void Notification::finish(int reason) {
  if (mDone) return;
  mDone = true;
  qInfo("notifications: %d closed (%d)", id, reason);
  if (onClosed) onClosed(reason);
  emit closed(reason);
  gLive.removeAll(this);
  for (auto& server : gServers) if (server) QMetaObject::invokeMethod(server, "refreshTracked");
  deleteLater();
}

NotificationServer::NotificationServer(QObject* parent) : QObject(parent) { gServers << this; }
NotificationServer::~NotificationServer() { gServers.removeAll(this); }

void NotificationServer::refreshTracked() {
  QList<QObject*> values;
  for (auto& n : gLive) if (n && n->tracked()) values << n.data();
  mTracked.setValues(values);
}

void NotificationServer::post(Notification* notification) {
  static int nextId = 0;
  notification->id = ++nextId;
  gLive << notification;
  for (auto& server : gServers) {
    if (server) emit server->notification(notification);
  }
  if (!notification->tracked()) {
    gLive.removeAll(notification);
    notification->deleteLater(); // nobody showed it
    return;
  }
  for (auto& server : gServers) if (server) server->refreshTracked();
}

} // namespace winakase::qs
