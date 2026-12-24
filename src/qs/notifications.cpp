#include "notifications.h"

#include <QFileInfo>
#include <QTimer>
#include <QUrl>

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

int NotificationServer::notify(const QStringList& a, QString& error) {
  bool ok = false;
  const int hintCount = a.value(6).toInt(&ok);
  if (!ok || hintCount < 0 || hintCount > 64 || a.value(5) != QLatin1String("0") || a.size() != 8 + hintCount * 3) {
    error = QStringLiteral("not a notification");
    return 0;
  }
  if (gServers.isEmpty()) {
    error = QStringLiteral("the shell shows no notifications yet");
    return 0;
  }
  QVariantMap hints;
  for (int i = 0; i < hintCount; i++) {
    const QString type = a[8 + i * 3], value = a[9 + i * 3];
    hints.insert(a[7 + i * 3], type == QLatin1String("b") ? QVariant(value == QLatin1String("true")) : type == QLatin1String("s") ? QVariant(value) : QVariant(value.toInt()));
  }
  Notification* n = nullptr;
  if (const int replaces = a[1].toInt())
    for (auto& live : gLive) if (live && live->id == replaces) n = live;
  const bool update = n;
  if (!n) n = new Notification;
  n->appName = a[0];
  n->appIcon = a[2];
  n->summary = a[3];
  n->body = a[4];
  n->expireTimeout = a.last().toDouble();
  n->urgency = hints.value(QStringLiteral("urgency"), 1).toInt();
  n->transient = hints.value(QStringLiteral("transient")).toBool();
  n->hints = hints;
  // Bash's /c/Users/me/picture.png, or an address.
  QString image = hints.value(QStringLiteral("image-path")).toString();
  if (image.size() > 2 && image[0] == QLatin1Char('/') && image[1].isLetter() && image[2] == QLatin1Char('/')) image = image.mid(1, 1).toUpper() + QLatin1Char(':') + image.mid(2);
  n->image = QFileInfo(image).isAbsolute() ? QUrl::fromLocalFile(image).toString() : image;
  if (!update) {
    post(n);
    return n->id;
  }
  emit n->appNameChanged();
  emit n->appIconChanged();
  emit n->summaryChanged();
  emit n->bodyChanged();
  emit n->imageChanged();
  emit n->urgencyChanged();
  emit n->expireTimeoutChanged();
  emit n->hintsChanged();
  return n->id;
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
