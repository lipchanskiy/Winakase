#pragma once

// Windows' notifications (toasts: Teams, Outlook, browsers, Store apps) shown by
// Omarchy's notification daemon, the way Linux apps' D-Bus notifications are.
//
//  - Read through UserNotificationListener (works unpackaged; the user can turn it off
//    under Settings > Privacy > Notifications). A worker thread follows the Action
//    Center: new toasts are posted to NotificationServer, ones that leave it (cleared
//    there, withdrawn by the app) close here too.
//  - Dismissing a card removes the toast from the Action Center; clicking it brings
//    the app's window forward, else starts the app.
//  - While the shell runs, Windows' own banners are off (each app's ShowBanner in the
//    Notifications settings), so a toast shows once, in our deck; the previous values
//    are journaled and put back on exit or by --restore after a crash.
//    WINAKASE_KEEP_BANNERS=1 leaves them alone.

#include <QString>

namespace winakase::qs::wintoasts {

void start(const QString& bannerJournal);
void stop();
// Puts back the banner settings a run changed (exit, or a crashed run's journal).
int restoreBanners(const QString& bannerJournal);

} // namespace winakase::qs::wintoasts
