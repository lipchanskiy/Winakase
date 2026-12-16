// C++/WinRT first: Qt's keyword macros (signals, slots, emit) must not reach its headers.
#include <winrt/base.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>

#include "wintoasts.h"

#include "apps.h"
#include "notifications.h"
#include "tray.h"
#include "wm/wm.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QSettings>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include <shellapi.h>

namespace winakase::qs::wintoasts {
namespace {

using namespace winrt::Windows::UI::Notifications;
using namespace winrt::Windows::UI::Notifications::Management;

constexpr auto kSettingsKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings";

struct Toast {
  quint32 id = 0;
  QString aumid, appName, summary, body;
  QImage logo;
  qint64 created = 0; // ms since epoch
};

std::thread gWorker;
std::atomic<bool> gQuit{false};
std::mutex gLock;
std::condition_variable gWake;
std::deque<std::function<void(UserNotificationListener&)>> gTasks; // run on the worker

QString gJournal;
QHash<QString, QString> gBanners; // aumid -> ShowBanner before us ("" = not set); main thread
QHash<quint32, QPointer<Notification>> gShown; // main thread

void queue(std::function<void(UserNotificationListener&)> task) {
  {
    std::lock_guard lock(gLock);
    gTasks.push_back(std::move(task));
  }
  gWake.notify_all();
}

QString str(const winrt::hstring& s) { return QString::fromWCharArray(s.c_str(), int(s.size())); }

// --- banners ---

void writeBannerJournal() {
  if (gJournal.isEmpty()) return;
  if (gBanners.isEmpty()) {
    QFile::remove(gJournal);
    return;
  }
  QSaveFile f(gJournal);
  if (!f.open(QIODevice::WriteOnly)) return;
  for (auto it = gBanners.cbegin(); it != gBanners.cend(); ++it)
    f.write((it.key() + QLatin1Char('\t') + (it.value().isEmpty() ? QStringLiteral("-") : it.value()) + QLatin1Char('\n')).toUtf8());
  f.commit();
}

// Turns Windows' banner off for one app, remembering what it was.
void muteBanner(const QString& aumid) {
  static const bool keep = qEnvironmentVariableIsSet("WINAKASE_KEEP_BANNERS");
  if (keep || aumid.isEmpty() || gBanners.contains(aumid)) return;
  const std::wstring path = std::wstring(kSettingsKey) + L"\\" + aumid.toStdWString();
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
  DWORD value = 0, size = sizeof(value), type = 0;
  const bool had = RegQueryValueExW(key, L"ShowBanner", nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS && type == REG_DWORD;
  if (had && value == 0) { // already off by the user: theirs, not ours to put back
    RegCloseKey(key);
    return;
  }
  gBanners.insert(aumid, had ? QString::number(value) : QString());
  writeBannerJournal(); // before the change: a crash right after still puts it back
  const DWORD off = 0;
  RegSetValueExW(key, L"ShowBanner", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&off), sizeof(off));
  RegCloseKey(key);
}

// Every app Windows has notification settings for: the ones that have notified.
void muteKnownBanners() {
  HKEY root = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_ENUMERATE_SUB_KEYS, &root) != ERROR_SUCCESS) return;
  QStringList apps;
  wchar_t name[512];
  for (DWORD i = 0;; ++i) {
    DWORD len = 512;
    if (RegEnumKeyExW(root, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
    apps << QString::fromWCharArray(name, int(len));
  }
  RegCloseKey(root);
  for (const QString& app : std::as_const(apps)) muteBanner(app);
  qInfo("notifications: Windows banners off for %d apps while the shell runs", int(gBanners.size()));
}

// --- the Action Center, on the worker ---

QImage logoOf(const UserNotification& n, QHash<QString, QImage>& cache, const QString& aumid) {
  if (auto it = cache.constFind(aumid); it != cache.cend()) return *it;
  QImage image;
  try {
    // Each step can come back empty (an app without a logo): null handles crash, not throw.
    auto app = n.AppInfo();
    auto display = app ? app.DisplayInfo() : nullptr;
    auto logo = display ? display.GetLogo(winrt::Windows::Foundation::Size{64, 64}) : nullptr;
    auto stream = logo ? logo.OpenReadAsync().get() : nullptr;
    if (!stream) {
      cache.insert(aumid, image);
      return image;
    }
    const auto size = static_cast<uint32_t>(stream.Size());
    if (size > 0 && size < 4 * 1024 * 1024) {
      winrt::Windows::Storage::Streams::Buffer buffer(size);
      auto read = stream.ReadAsync(buffer, size, winrt::Windows::Storage::Streams::InputStreamOptions::None).get();
      image = QImage::fromData(QByteArray(reinterpret_cast<const char*>(read.data()), int(read.Length())));
    }
  } catch (...) {
  }
  cache.insert(aumid, image);
  return image;
}

Toast read(const UserNotification& n, QHash<QString, QImage>& logos) {
  Toast t;
  t.id = n.Id();
  try {
    if (auto app = n.AppInfo()) {
      t.aumid = str(app.AppUserModelId());
      if (auto display = app.DisplayInfo()) t.appName = str(display.DisplayName());
    }
  } catch (...) {
  }
  try {
    auto toast = n.Notification();
    auto visual = toast ? toast.Visual() : nullptr;
    auto binding = visual ? visual.GetBinding(KnownNotificationBindings::ToastGeneric()) : nullptr;
    if (binding) {
      QStringList lines;
      for (const auto& text : binding.GetTextElements()) lines << str(text.Text());
      t.summary = lines.value(0);
      t.body = lines.mid(1).join(QLatin1Char('\n'));
    }
  } catch (...) {
  }
  const auto ticks = winrt::clock::to_sys(n.CreationTime());
  t.created = std::chrono::duration_cast<std::chrono::milliseconds>(ticks.time_since_epoch()).count();
  if (!t.aumid.isEmpty()) t.logo = logoOf(n, logos, t.aumid);
  return t;
}

void showToast(const Toast& t);
void withdrawToast(quint32 id);

void work() {
  winrt::init_apartment(winrt::apartment_type::multi_threaded);
  try {
    auto listener = UserNotificationListener::Current();
    const auto access = listener.RequestAccessAsync().get();
    if (access != UserNotificationListenerAccessStatus::Allowed) {
      qWarning("notifications: Windows denies reading notifications (Settings > Privacy > Notifications)");
      return;
    }
    // Packaged apps get a change event; an unpackaged process may not, then it looks
    // every second.
    bool events = false;
    try {
      listener.NotificationChanged([](auto&&, auto&&) { gWake.notify_all(); });
      events = true;
    } catch (const winrt::hresult_error&) {
    }
    qInfo("notifications: following Windows' notifications (%s)", events ? "change events" : "polling");
    QHash<QString, QImage> logos;
    QSet<quint32> known;
    bool first = true;
    while (!gQuit) {
      std::deque<std::function<void(UserNotificationListener&)>> tasks;
      {
        std::lock_guard lock(gLock);
        tasks.swap(gTasks);
      }
      for (auto& task : tasks) {
        try {
          task(listener);
        } catch (...) {
        }
      }
      try {
        const auto all = listener.GetNotificationsAsync(NotificationKinds::Toast).get();
        QSet<quint32> now;
        for (const auto& n : all) {
          now.insert(n.Id());
          // Those already waiting in the Action Center when the shell starts stay
          // there: the deck is for what arrives.
          if (first || known.contains(n.Id())) continue;
          const Toast t = read(n, logos);
          QMetaObject::invokeMethod(qApp, [t] { showToast(t); }, Qt::QueuedConnection);
        }
        for (quint32 id : std::as_const(known))
          if (!now.contains(id)) QMetaObject::invokeMethod(qApp, [id] { withdrawToast(id); }, Qt::QueuedConnection);
        known = now;
        first = false;
      } catch (const winrt::hresult_error& e) {
        qWarning("notifications: reading the Action Center failed (0x%08x)", unsigned(e.code()));
      }
      std::unique_lock lock(gLock);
      gWake.wait_for(lock, std::chrono::milliseconds(events ? 5000 : 700), [] { return gQuit || !gTasks.empty(); });
    }
  } catch (const winrt::hresult_error& e) {
    qWarning("notifications: no access to Windows' notifications (0x%08x)", unsigned(e.code()));
  }
  winrt::uninit_apartment();
}

// --- cards, on the main thread ---

void bringForward(const QString& aumid) {
  auto* wm = wm::WindowManager::instance();
  if (wm) {
    HWND best = nullptr;
    for (const auto& w : wm->windows()) {
      if (DesktopEntries::appIdOf(w.hwnd).compare(aumid, Qt::CaseInsensitive) == 0) {
        best = w.hwnd;
        break;
      }
    }
    if (best) {
      wm->focusWindow(best);
      return;
    }
  }
  // Not open (or not ours): start it as the Start menu does; a running single-instance
  // app (Teams, Outlook) comes forward from that too.
  const QString target = QStringLiteral("shell:AppsFolder\\") + aumid;
  ShellExecuteW(nullptr, L"open", L"explorer.exe", reinterpret_cast<LPCWSTR>(target.utf16()), nullptr, SW_SHOWNORMAL);
}

void showToast(const Toast& t) {
  if (gShown.contains(t.id)) return;
  muteBanner(t.aumid); // an app that notifies for the first time
  if (t.summary.isEmpty() && t.body.isEmpty()) return;
  auto* n = new Notification;
  n->appName = t.appName;
  n->summary = t.summary.isEmpty() ? t.appName : t.summary;
  n->body = t.body;
  QImage logo = t.logo;
  if (auto* entry = qobject_cast<DesktopEntry*>(DesktopEntries::instance() ? DesktopEntries::instance()->heuristicLookup(t.aumid) : nullptr)) {
    n->appIcon = entry->id;
    // No logo from the toast's app info (desktop apps): its Start menu icon.
    if (logo.isNull()) {
      QSize size;
      logo = AppIconProvider().requestImage(entry->id, &size, QSize(64, 64));
    }
  }
  if (!logo.isNull()) n->image = QStringLiteral("image://qsimage/%1/0").arg(registerTrayImage(logo));
  const QString aumid = t.aumid;
  const quint32 id = t.id;
  n->actions << new NotificationAction(QStringLiteral("default"), QString(), [aumid] { bringForward(aumid); }, n);
  n->onClosed = [id](int reason) {
    gShown.remove(id);
    // Dismissed here (or clicked): gone from the Action Center too. Expired cards stay
    // there, as Windows keeps a toast after its banner.
    if (reason == 2) queue([id](UserNotificationListener& l) { l.RemoveNotification(id); });
  };
  gShown.insert(id, n);
  qInfo("notifications: Windows toast from %s", qPrintable(t.appName));
  NotificationServer::post(n);
}

void withdrawToast(quint32 id) {
  QPointer<Notification> n = gShown.take(id);
  if (!n) return;
  n->onClosed = nullptr; // cleared in the Action Center or withdrawn by the app
  n->finish(3);
}

} // namespace

int restoreBanners(const QString& bannerJournal) {
  QFile f(bannerJournal);
  if (!f.open(QIODevice::ReadOnly)) return 0;
  int n = 0;
  for (const QByteArray& raw : f.readAll().split('\n')) {
    const QString line = QString::fromUtf8(raw);
    const int tab = line.indexOf(QLatin1Char('\t'));
    if (tab <= 0) continue;
    const std::wstring path = std::wstring(kSettingsKey) + L"\\" + line.left(tab).toStdWString();
    const QString before = line.mid(tab + 1);
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) continue;
    if (before == QLatin1String("-")) {
      RegDeleteValueW(key, L"ShowBanner");
    } else {
      const DWORD value = before.toULong();
      RegSetValueExW(key, L"ShowBanner", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    }
    RegCloseKey(key);
    ++n;
  }
  f.close();
  QFile::remove(bannerJournal);
  return n;
}

void start(const QString& bannerJournal) {
  gJournal = bannerJournal;
  if (const int n = restoreBanners(bannerJournal)) qInfo("notifications: put back %d banner settings a previous run left", n);
  muteKnownBanners();
  gQuit = false;
  gWorker = std::thread(work);
}

void stop() {
  if (gWorker.joinable()) {
    gQuit = true;
    gWake.notify_all();
    gWorker.join();
  }
  gBanners.clear();
  const int n = restoreBanners(gJournal);
  if (n) qInfo("notifications: Windows banners back for %d apps", n);
}

} // namespace winakase::qs::wintoasts
