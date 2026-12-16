#include "tray.h"

#include "notifications.h"

#include <QFileInfo>
#include <QMutex>
#include <QSet>

#include <objbase.h>
#include <shellapi.h>

namespace winakase::qs {
namespace {

// What Shell_NotifyIcon sends in WM_COPYDATA (dwData 1): handles as 32 bits, the
// layout of the full NOTIFYICONDATAW whatever the app passed.
struct WireNotifyIconData {
  DWORD cbSize;
  DWORD hWnd;
  UINT uID;
  UINT uFlags;
  UINT uCallbackMessage;
  DWORD hIcon;
  WCHAR szTip[128];
  DWORD dwState;
  DWORD dwStateMask;
  WCHAR szInfo[256];
  UINT uVersion; // union with uTimeout
  WCHAR szInfoTitle[64];
  DWORD dwInfoFlags;
  GUID guidItem;
  DWORD hBalloonIcon;
};

struct WireTrayData {
  DWORD magic; // 0x34753423
  DWORD message;
  WireNotifyIconData nid;
};

SystemTray* gTray = nullptr;
QMutex gImagesLock;
QHash<int, QImage> gImages;
int gSerial = 0;

LRESULT CALLBACK trayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (gTray && (msg == WM_COPYDATA)) return gTray->handle(msg, wParam, lParam);
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

QString processPath(HWND hwnd) {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  wchar_t path[MAX_PATH];
  DWORD size = MAX_PATH;
  QString result;
  if (QueryFullProcessImageNameW(process, 0, path, &size)) result = QString::fromWCharArray(path, int(size));
  CloseHandle(process);
  return result;
}

// The name the app gives itself (its FileDescription), as the taskbar shows it.
QString describe(const QString& path) {
  const std::wstring file = path.toStdWString();
  DWORD ignored = 0;
  const DWORD size = GetFileVersionInfoSizeW(file.c_str(), &ignored);
  if (!size) return {};
  QByteArray data(int(size), Qt::Uninitialized);
  if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data())) return {};
  struct Translation { WORD language, codePage; }* translations = nullptr;
  UINT length = 0;
  if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &length) || length < sizeof(Translation))
    return {};
  const std::wstring key = QStringLiteral("\\StringFileInfo\\%1%2\\FileDescription")
                               .arg(translations[0].language, 4, 16, QLatin1Char('0'))
                               .arg(translations[0].codePage, 4, 16, QLatin1Char('0'))
                               .toStdWString();
  wchar_t* value = nullptr;
  if (!VerQueryValueW(data.data(), key.c_str(), reinterpret_cast<void**>(&value), &length) || !length) return {};
  return QString::fromWCharArray(value).trimmed();
}

QString text(const WCHAR* chars, size_t max) {
  size_t n = 0;
  while (n < max && chars[n]) n++;
  return QString::fromWCharArray(chars, int(n));
}

} // namespace

HWND explorerTray() {
  for (HWND w = FindWindowExW(nullptr, nullptr, L"Shell_TrayWnd", nullptr); w; w = FindWindowExW(nullptr, w, L"Shell_TrayWnd", nullptr)) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return w;
  }
  return nullptr;
}

// ---------------------------------------------------------------- item

void SystemTrayItem::click(UINT down, UINT up, UINT after) {
  if (!IsWindow(owner) || !callback) return;
  DWORD pid = 0;
  GetWindowThreadProcessId(owner, &pid);
  AllowSetForegroundWindow(pid); // so its window or menu can come to the front
  POINT at;
  GetCursorPos(&at);
  auto send = [&](UINT what) {
    if (!what) return;
    if (version >= 4)
      SendNotifyMessageW(owner, callback, MAKEWPARAM(at.x, at.y), MAKELPARAM(what, uid));
    else
      SendNotifyMessageW(owner, callback, WPARAM(uid), LPARAM(what));
  };
  send(down);
  send(up);
  if (version >= 3) send(after); // as Explorer does: NIN_SELECT, WM_CONTEXTMENU
}

void SystemTrayItem::activate() { click(WM_LBUTTONDOWN, WM_LBUTTONUP, NIN_SELECT); }
void SystemTrayItem::secondaryActivate() { click(WM_MBUTTONDOWN, WM_MBUTTONUP, 0); }

void SystemTrayItem::display(QObject* window, int x, int y) {
  Q_UNUSED(window) Q_UNUSED(x) Q_UNUSED(y) // the app places its menu at the pointer
  click(WM_RBUTTONDOWN, WM_RBUTTONUP, WM_CONTEXTMENU);
}

// ---------------------------------------------------------------- tray

SystemTray::SystemTray(QObject* parent) : QObject(parent) {
  gTray = this;
  mTimer.setInterval(2000);
  connect(&mTimer, &QTimer::timeout, this, [this] {
    prune();
    keepFirst();
  });
}

SystemTray::~SystemTray() {
  if (mHwnd) DestroyWindow(mHwnd); // apps reach Explorer's tray again, which has all the icons
  gTray = nullptr;
}

void SystemTray::start() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = trayProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"Shell_TrayWnd";
  RegisterClassExW(&wc);
  mHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Shell_TrayWnd", nullptr, WS_POPUP, 0, 0, 0, 0, nullptr,
                          nullptr, wc.hInstance, nullptr);
  if (!mHwnd) {
    qWarning("tray: could not create the tray window (%lu)", GetLastError());
    return;
  }
  // Messages from other processes' lower integrity levels too (an app run unelevated
  // talks to an elevated shell).
  ChangeWindowMessageFilterEx(mHwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
  keepFirst();
  mTimer.start();
  // Every app adds its icons again, now to us.
  PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
  qInfo("tray: receiving notification icons");
}

// Shell_NotifyIcon takes the first Shell_TrayWnd in z-order: stay ahead of Explorer's.
void SystemTray::keepFirst() {
  if (!mHwnd) return;
  if (FindWindowW(L"Shell_TrayWnd", nullptr) != mHwnd)
    SetWindowPos(mHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

LRESULT SystemTray::handle(UINT msg, WPARAM wParam, LPARAM lParam) {
  // Everything goes on to Explorer, so its tray and its appbar list (dwData 0) stay right.
  // A balloon is ours to show: Explorer would show it as a toast too, so it goes on
  // without one.
  const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
  COPYDATASTRUCT stripped{};
  QByteArray copy;
  LPARAM onward = lParam;
  if (msg == WM_COPYDATA && data && data->dwData == 1 && data->cbData >= offsetof(WireTrayData, nid) + offsetof(WireNotifyIconData, dwState)) {
    const auto* tray = static_cast<const WireTrayData*>(data->lpData);
    if (tray->magic == 0x34753423 && (tray->nid.uFlags & NIF_INFO)) {
      copy = QByteArray(static_cast<const char*>(data->lpData), int(data->cbData));
      reinterpret_cast<WireTrayData*>(copy.data())->nid.uFlags &= ~UINT(NIF_INFO);
      stripped = *data;
      stripped.lpData = copy.data();
      onward = reinterpret_cast<LPARAM>(&stripped);
    }
  }
  LRESULT forwarded = 0;
  if (HWND explorer = explorerTray()) {
    DWORD_PTR result = 0;
    if (SendMessageTimeoutW(explorer, msg, wParam, onward, SMTO_ABORTIFHUNG, 2000, &result)) forwarded = LRESULT(result);
  }
  if (msg != WM_COPYDATA || !data || data->dwData != 1 || data->cbData < offsetof(WireTrayData, nid) + offsetof(WireNotifyIconData, szTip))
    return forwarded;
  const auto* tray = static_cast<const WireTrayData*>(data->lpData);
  if (tray->magic != 0x34753423) return forwarded;
  notify(tray->message, &tray->nid, data->cbData - offsetof(WireTrayData, nid));
  return TRUE; // ours, whatever Explorer said (it refuses an add of an icon it has)
}

void SystemTray::notify(DWORD message, const void* raw, size_t size) {
  WireNotifyIconData nid{};
  memcpy(&nid, raw, qMin(size, sizeof(nid)));
  const bool hasGuid = (nid.uFlags & NIF_GUID) && size >= offsetof(WireNotifyIconData, hBalloonIcon);
  const HWND owner = reinterpret_cast<HWND>(static_cast<quintptr>(nid.hWnd));
  QString key;
  if (hasGuid) {
    wchar_t guid[64];
    StringFromGUID2(nid.guidItem, guid, 64);
    key = QString::fromWCharArray(guid);
  } else {
    key = QStringLiteral("%1:%2").arg(quintptr(owner), 0, 16).arg(nid.uID);
  }
  SystemTrayItem* item = nullptr;
  for (auto* i : std::as_const(mList)) {
    if (i->key == key) item = i;
  }

  switch (message) {
  case NIM_DELETE:
    if (item) {
      mList.removeAll(item);
      publish();
      item->deleteLater();
    }
    return;
  case NIM_SETVERSION:
    if (item) item->version = nid.uVersion;
    return;
  case NIM_ADD:
  case NIM_MODIFY:
    break;
  default:
    return;
  }

  const bool added = !item;
  if (added) {
    if (message == NIM_MODIFY && !IsWindow(owner)) return;
    item = new SystemTrayItem(this);
    item->key = key;
    item->owner = owner;
    item->uid = nid.uID;
    const QString path = processPath(owner);
    const QString name = QFileInfo(path).completeBaseName();
    const QString description = describe(path);
    item->mTitle = description.isEmpty() ? name : description;
    QString id = name.toLower();
    for (auto* i : std::as_const(mList)) {
      if (i->mId == id) id += QLatin1Char('-') + QString::number(nid.uID); // a second icon of one app
    }
    item->mId = id;
  }
  if (IsWindow(owner)) item->owner = owner;
  item->uid = nid.uID;
  if (nid.uFlags & NIF_MESSAGE) item->callback = nid.uCallbackMessage;
  if (nid.uFlags & NIF_TIP) item->mTip = text(nid.szTip, 128).split(QLatin1Char('\n')).first();
  if (nid.uFlags & NIF_STATE) {
    const bool hidden = (nid.dwStateMask & NIS_HIDDEN) && (nid.dwState & NIS_HIDDEN);
    if (nid.dwStateMask & NIS_HIDDEN) item->mStatus = hidden ? TrayStatus::Passive : TrayStatus::Active;
  }
  if (nid.uFlags & NIF_ICON) {
    const HICON icon = reinterpret_cast<HICON>(static_cast<quintptr>(nid.hIcon));
    QImage image = icon ? QImage::fromHICON(icon) : QImage();
    if (image.isNull()) qWarning("tray: %s: icon not readable", qPrintable(item->mId));
    if (!image.isNull()) {
      QMutexLocker lock(&gImagesLock);
      if (item->serial) gImages.remove(item->serial);
      item->serial = ++gSerial;
      gImages.insert(item->serial, image);
      item->mIcon = QStringLiteral("image://wintray/%1").arg(item->serial);
    }
  }
  if ((nid.uFlags & NIF_INFO) && size >= offsetof(WireNotifyIconData, dwInfoFlags) + sizeof(DWORD)) showBalloon(item, &nid);
  if (added) {
    mList << item;
    qInfo("tray: %s added an icon", qPrintable(item->mId));
    publish();
  }
  emit item->changed();
}

void SystemTrayItem::tell(UINT what) {
  if (!IsWindow(owner) || !callback) return;
  if (version >= 4) {
    POINT at{};
    SendNotifyMessageW(owner, callback, MAKEWPARAM(at.x, at.y), MAKELPARAM(what, uid));
  } else {
    SendNotifyMessageW(owner, callback, WPARAM(uid), LPARAM(what));
  }
}

int registerTrayImage(const QImage& image) {
  QMutexLocker lock(&gImagesLock);
  gImages.insert(++gSerial, image);
  return gSerial;
}

// NIF_INFO: the app's balloon, shown as a notification. An empty text takes it back.
void SystemTray::showBalloon(SystemTrayItem* item, const void* raw) {
  const auto& nid = *static_cast<const WireNotifyIconData*>(raw);
  const QString body = text(nid.szInfo, 256);
  const QString title = text(nid.szInfoTitle, 64);
  if (auto* old = qobject_cast<Notification*>(item->balloon.data())) {
    old->onClosed = nullptr; // replaced or withdrawn, not dismissed by the user
    old->finish(3);
  }
  if (body.isEmpty() && title.isEmpty()) return;

  auto* n = new Notification;
  n->appName = item->mTitle;
  n->summary = title.isEmpty() ? item->mTitle : title;
  n->body = body;
  const DWORD kind = nid.dwInfoFlags & NIIF_ICON_MASK;
  if (kind == NIIF_ERROR) n->urgency = 2;
  // NIIF_USER: the balloon's own icon, else the tray icon. Served as Quickshell's
  // image:// form, which Omarchy's notifications accept.
  int serial = item->serial;
  if (kind == NIIF_USER && nid.hBalloonIcon) {
    const QImage image = QImage::fromHICON(reinterpret_cast<HICON>(static_cast<quintptr>(nid.hBalloonIcon)));
    if (!image.isNull()) {
      QMutexLocker lock(&gImagesLock);
      serial = ++gSerial;
      gImages.insert(serial, image);
    }
  }
  if (serial) n->image = QStringLiteral("image://qsimage/%1/0").arg(serial);
  QPointer<SystemTrayItem> target(item);
  n->actions << new NotificationAction(QStringLiteral("default"), QString(), [target] {
    if (target) target->tell(NIN_BALLOONUSERCLICK);
  }, n);
  n->onClosed = [target](int reason) {
    if (target && reason != 3) target->tell(NIN_BALLOONTIMEOUT);
  };
  item->balloon = n;
  qInfo("tray: %s shows a notification", qPrintable(item->mId));
  item->tell(NIN_BALLOONSHOW);
  NotificationServer::post(n);
}

void SystemTray::publish() {
  QList<QObject*> values;
  for (auto* i : std::as_const(mList)) values << i;
  mItems.setValues(values);
}

// An app that exits without deleting its icon leaves it: Explorer drops those when the
// pointer passes over them, we look every few seconds.
void SystemTray::prune() {
  bool removed = false;
  for (auto* i : QList<SystemTrayItem*>(mList)) {
    if (IsWindow(i->owner)) continue;
    mList.removeAll(i);
    i->deleteLater();
    removed = true;
  }
  if (removed) publish();
}

QImage SystemTray::image(int serial) {
  QMutexLocker lock(&gImagesLock);
  return gImages.value(serial);
}

QImage TrayImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
  // "N" (image://wintray/N) or "N/0" (image://qsimage/N/0).
  QImage image = SystemTray::image(id.section(QLatin1Char('?'), 0, 0).section(QLatin1Char('/'), 0, 0).toInt());
  if (image.isNull()) qWarning("tray: no image for %s (%d known)", qPrintable(id), int(gImages.size()));
  if (!image.isNull() && requestedSize.width() > 0 && requestedSize.height() > 0 && requestedSize != image.size())
    image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  if (size) *size = image.size();
  return image;
}

} // namespace winakase::qs
