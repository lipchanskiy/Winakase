#include "apps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QtQml/qqml.h>

#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <knownfolders.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlguid.h>

namespace winakase::qs {
namespace {

DesktopEntries* gInstance = nullptr;
QMutex gNamesLock;
QHash<QString, QString> gParsingNames; // id -> parsing name, for the icon thread
QHash<QString, QString> gDrawnIcons;   // id -> the icon set's drawing of it

QString fromCo(PWSTR text) {
  if (!text) return {};
  const QString s = QString::fromWCharArray(text);
  CoTaskMemFree(text);
  return s;
}

QString slug(const QString& text) {
  static const QRegularExpression other(QStringLiteral("[^a-z0-9]+"));
  QString s = text.toLower();
  s.replace(other, QStringLiteral("-"));
  while (s.startsWith(QLatin1Char('-'))) s.remove(0, 1);
  while (s.endsWith(QLatin1Char('-'))) s.chop(1);
  return s;
}

QString programKey(const QString& path) {
  QString name = QFileInfo(path).fileName().toLower();
  if (name.endsWith(QLatin1String(".exe"))) name.chop(4);
  return name;
}

// Start menu entries that are not apps: uninstallers, readmes, help, web links.
bool isClutter(const QString& name, const QString& target) {
  static const QRegularExpression words(QStringLiteral(R"re(\b(uninstall|uninstaller|readme|read me|release notes|help|documentation|license|website)\b)re"),
                                        QRegularExpression::CaseInsensitiveOption);
  if (words.match(name).hasMatch()) return true;
  if (target.isEmpty()) return false;
  const QString suffix = QFileInfo(target).suffix().toLower();
  return !suffix.isEmpty() && suffix != QLatin1String("exe") && suffix != QLatin1String("msc") && suffix != QLatin1String("lnk");
}

QString itemString(IShellItem2* item, const PROPERTYKEY& key) {
  PWSTR value = nullptr;
  if (FAILED(item->GetString(key, &value))) return {};
  return fromCo(value);
}

// The shortcuts pinned to the Windows taskbar: (AppUserModelID, target program).
QList<QPair<QString, QString>> taskbarPins() {
  QList<QPair<QString, QString>> pins;
  const QString dir = qEnvironmentVariable("APPDATA") + QStringLiteral("/Microsoft/Internet Explorer/Quick Launch/User Pinned/TaskBar");
  QDir pinned(dir);
  QFileInfoList files = pinned.entryInfoList({QStringLiteral("*.lnk")}, QDir::Files);
  // Taskbar order is not in the folder; creation time is the order they were pinned in.
  std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) { return a.birthTime() < b.birthTime(); });
  for (const QFileInfo& file : files) {
    IShellItem2* item = nullptr;
    if (FAILED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(file.absoluteFilePath()).utf16()), nullptr,
                                           IID_PPV_ARGS(&item))))
      continue;
    pins.append({itemString(item, PKEY_AppUserModel_ID), itemString(item, PKEY_Link_TargetParsingPath)});
    item->Release();
  }
  return pins;
}

} // namespace

void DesktopEntry::execute() const {
  if (gInstance) gInstance->launch(id);
}

DesktopEntries::DesktopEntries(const QString& shellJson, QObject* parent)
    : QObject(parent), mShellJson(shellJson), mList(new ObjectList(this)) {
  gInstance = this;
}

DesktopEntries::~DesktopEntries() {
  if (mRegistration) SHChangeNotifyDeregister(mRegistration);
  if (mWatcher) DestroyWindow(mWatcher);
  if (gInstance == this) gInstance = nullptr;
}

DesktopEntries* DesktopEntries::instance() { return gInstance; }

void DesktopEntries::setIcons(const QString& drawn, const QString& names) {
  mDrawnIcons = drawn;
  QFile file(names);
  if (file.open(QIODevice::ReadOnly | QIODevice::Text))
    for (const QString& line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
      const QStringList words = line.simplified().split(QLatin1Char(' '));
      if (words.size() == 2 && !words[0].startsWith(QLatin1Char('#'))) mIconNames.insert(words[0], words[1]);
    }
}

QString DesktopEntries::drawnIcon(const QString& id, const QString& target) const {
  if (mDrawnIcons.isEmpty()) return {};
  for (const QString& name : {mIconNames.value(id), id, programKey(target)}) {
    // Windows' own hosts start many an app that isn't theirs.
    if (name.isEmpty() || name == QLatin1String("plain") || name == QLatin1String("windows")) continue;
    const QString file = mDrawnIcons + QLatin1Char('/') + name + QStringLiteral(".svg");
    if (QFileInfo::exists(file)) return file;
  }
  return {};
}

// Windows lists a new app a few seconds after its shortcut appears, and a Store app has no
// shortcut at all, so it is the list itself (shell:AppsFolder) that is followed.
void DesktopEntries::watch() {
  mSoon.setSingleShot(true);
  mSoon.setInterval(1000);
  mLater.setSingleShot(true);
  mLater.setInterval(10000);
  connect(&mSoon, &QTimer::timeout, this, &DesktopEntries::refresh);
  connect(&mLater, &QTimer::timeout, this, &DesktopEntries::refresh);

  static constexpr UINT kChanged = WM_APP + 1;
  WNDCLASSW wc{};
  wc.lpszClassName = L"winakase-apps-watch";
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpfnWndProc = [](HWND hwnd, UINT message, WPARAM wp, LPARAM lp) -> LRESULT {
    if (message != kChanged) return DefWindowProcW(hwnd, message, wp, lp);
    if (gInstance) gInstance->changed();
    return 0;
  };
  RegisterClassW(&wc);
  mWatcher = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
  PIDLIST_ABSOLUTE folder = nullptr;
  if (mWatcher && SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, &folder))) {
    const SHChangeNotifyEntry entry{folder, TRUE};
    mRegistration = SHChangeNotifyRegister(mWatcher, SHCNRF_ShellLevel | SHCNRF_InterruptLevel | SHCNRF_NewDelivery,
                                           SHCNE_UPDATEDIR | SHCNE_UPDATEITEM | SHCNE_CREATE | SHCNE_DELETE | SHCNE_RENAMEITEM,
                                           kChanged, 1, &entry);
    CoTaskMemFree(folder);
  }
  if (!mRegistration) qWarning("apps: Windows does not tell of new apps");
  // omarchy-theme-set-icons writes icons.revision when it has drawn: another set or theme.
  if (!mDrawnIcons.isEmpty()) {
    const QString current = QFileInfo(mDrawnIcons).path();
    auto* drawn = new QFileSystemWatcher({current}, this);
    if (const QString revision = mDrawnIcons + QStringLiteral(".revision"); QFileInfo::exists(revision)) drawn->addPath(revision);
    connect(drawn, &QFileSystemWatcher::fileChanged, this, &DesktopEntries::changed);
    connect(drawn, &QFileSystemWatcher::directoryChanged, this, [this, drawn] {
      const QString revision = mDrawnIcons + QStringLiteral(".revision");
      if (!drawn->files().contains(revision) && QFileInfo::exists(revision)) {
        drawn->addPath(revision);
        changed();
      }
    });
  }
}

void DesktopEntries::changed() {
  if (!mSoon.isActive()) mSoon.start(); // not put off by a stream of changes
  mLater.start();
}

void DesktopEntries::refresh() {
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  IShellItem* folder = nullptr;
  IEnumShellItems* items = nullptr;
  if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))) ||
      FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) {
    qWarning("apps: cannot list shell:AppsFolder");
    if (folder) folder->Release();
    if (SUCCEEDED(init)) CoUninitialize();
    return;
  }
  QList<QObject*> values;
  QHash<QString, DesktopEntry*> byId, byAumid, byProgram;
  QHash<QString, QString> names;
  QStringList seen;
  QHash<QString, QString> drawn;
  QFile revisionFile(mDrawnIcons + QStringLiteral(".revision"));
  const QString revision = !mDrawnIcons.isEmpty() && revisionFile.open(QIODevice::ReadOnly) ? QString::fromLatin1(revisionFile.readLine()).section(QLatin1Char('\t'), 0, 0).trimmed() : QString();
  IShellItem* child = nullptr;
  while (items->Next(1, &child, nullptr) == S_OK) {
    PWSTR text = nullptr;
    QString name, parsing;
    if (SUCCEEDED(child->GetDisplayName(SIGDN_NORMALDISPLAY, &text))) name = fromCo(text);
    if (SUCCEEDED(child->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &text))) parsing = fromCo(text);
    QString aumid, target;
    IShellItem2* item2 = nullptr;
    if (SUCCEEDED(child->QueryInterface(IID_PPV_ARGS(&item2)))) {
      aumid = itemString(item2, PKEY_AppUserModel_ID);
      target = itemString(item2, PKEY_Link_TargetParsingPath);
      item2->Release();
    }
    child->Release();
    if (name.isEmpty() || parsing.isEmpty() || isClutter(name, target)) continue;
    // Desktop programs without a shortcut of their own are listed by path.
    if (target.isEmpty() && parsing.contains(QLatin1Char('\\')) && parsing.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
      target = parsing;
    if (aumid.isEmpty() && !parsing.contains(QLatin1Char('\\'))) aumid = parsing;

    QString id = slug(name);
    if (id.isEmpty()) id = QStringLiteral("app");
    for (int n = 2; byId.contains(id); n++) id = slug(name) + QLatin1Char('-') + QString::number(n);

    auto* entry = new DesktopEntry(mList);
    entry->id = id;
    entry->name = name;
    entry->icon = QStringLiteral("image://appicon/") + id;
    // The drawing changes with the theme: another address, or the old picture stays.
    const QString drawing = drawnIcon(id, target);
    if (!drawing.isEmpty()) {
      entry->icon += QStringLiteral("?drawn=") + revision;
      drawn.insert(id, drawing);
    }
    entry->parsingName = parsing;
    entry->aumid = aumid;
    entry->target = target;
    entry->startupClass = target.isEmpty() ? QString() : programKey(target);
    entry->execString = QStringLiteral("explorer.exe shell:AppsFolder\\") + parsing;
    entry->command = {QStringLiteral("explorer.exe"), QStringLiteral("shell:AppsFolder\\") + parsing};
    if (!target.isEmpty()) entry->keywords << QFileInfo(target).completeBaseName();
    values << entry;
    byId.insert(id, entry);
    names.insert(id, parsing);
    seen << id + QLatin1Char('\n') + name + QLatin1Char('\n') + parsing + QLatin1Char('\n') + aumid + QLatin1Char('\n') + target + QLatin1Char('\n') + entry->icon;
    if (!aumid.isEmpty()) byAumid.insert(aumid.toLower(), entry);
    if (!entry->startupClass.isEmpty() && !byProgram.contains(entry->startupClass)) byProgram.insert(entry->startupClass, entry);
  }
  items->Release();
  folder->Release();
  seen.sort();
  if (seen == mSeen) {
    qDeleteAll(values);
    if (SUCCEEDED(init)) CoUninitialize();
    return;
  }
  mSeen = seen;

  std::sort(values.begin(), values.end(), [](QObject* a, QObject* b) {
    return static_cast<DesktopEntry*>(a)->name.compare(static_cast<DesktopEntry*>(b)->name, Qt::CaseInsensitive) < 0;
  });
  {
    QMutexLocker lock(&gNamesLock);
    gParsingNames = names;
    gDrawnIcons = drawn;
  }
  const QList<QObject*> old = mList->values();
  mById = byId;
  mByAumid = byAumid;
  mByProgram = byProgram;
  mList->setValues(values);
  for (QObject* o : old) o->deleteLater();
  qInfo("apps: %d apps from the Start menu, %d drawn by the icon set", int(values.size()), int(drawn.size()));
  seedPins();
  if (SUCCEEDED(init)) CoUninitialize();
}

// Omarchy's default pins name Linux apps. The first time the dock has none of ours, it
// gets what is pinned to the Windows taskbar, in that order.
void DesktopEntries::seedPins() {
  QFile file(mShellJson);
  if (!file.open(QIODevice::ReadOnly)) return;
  QJsonParseError error{};
  QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
  file.close();
  if (error.error != QJsonParseError::NoError || !doc.isObject()) return;
  QJsonObject root = doc.object();
  QJsonObject dock = root.value(QStringLiteral("dock")).toObject();
  const QJsonArray current = dock.value(QStringLiteral("pinned")).toArray();
  if (!current.isEmpty()) {
    for (const auto& v : current) {
      if (mById.contains(v.toString())) return; // pins of ours already
    }
  } else if (dock.contains(QStringLiteral("pinned"))) {
    return; // the user unpinned everything
  }
  QJsonArray pins;
  QSet<QString> seen;
  for (const auto& [aumid, target] : taskbarPins()) {
    DesktopEntry* entry = aumid.isEmpty() ? nullptr : mByAumid.value(aumid.toLower());
    if (!entry && !target.isEmpty()) {
      for (DesktopEntry* e : std::as_const(mById)) {
        if (!e->target.isEmpty() && e->target.compare(target, Qt::CaseInsensitive) == 0) {
          entry = e;
          break;
        }
      }
      if (!entry) entry = mByProgram.value(programKey(target));
    }
    if (entry && !seen.contains(entry->id)) {
      seen.insert(entry->id);
      pins.append(entry->id);
    }
  }
  dock.insert(QStringLiteral("pinned"), pins);
  root.insert(QStringLiteral("dock"), dock);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
  file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
  qInfo("apps: dock pins from the taskbar: %d", int(pins.size()));
}

QObject* DesktopEntries::byId(const QString& id) const {
  QString key = id;
  if (key.endsWith(QLatin1String(".desktop"))) key.chop(8);
  if (auto* entry = mById.value(key)) return entry;
  // The agents' apps by the names Omarchy's agents panel asks for.
  static const QHash<QString, QString> names{{QStringLiteral("com.anthropic.Claude"), QStringLiteral("claude")},
                                             {QStringLiteral("chatgpt"), QStringLiteral("codex")},
                                             {QStringLiteral("ai.opencode.desktop"), QStringLiteral("opencode")},
                                             {QStringLiteral("hermes-desktop"), QStringLiteral("hermes")}};
  return mById.value(names.value(key));
}

QObject* DesktopEntries::heuristicLookup(const QString& name) const {
  if (name.isEmpty()) return nullptr;
  const QString lower = name.toLower();
  if (auto* e = mByAumid.value(lower)) return e;
  if (auto* e = mByProgram.value(programKey(lower))) return e;
  return mById.value(slug(name));
}

QString DesktopEntries::parsingNameOf(const QString& id) const {
  auto* e = mById.value(id);
  return e ? e->parsingName : QString();
}

bool DesktopEntries::launch(const QString& id) const {
  QString key = id;
  if (key.endsWith(QLatin1String(".desktop"))) key.chop(8);
  QString parsing = parsingNameOf(key);
  if (parsing.isEmpty())
    if (auto* entry = qobject_cast<DesktopEntry*>(heuristicLookup(key))) parsing = entry->parsingName;
  if (parsing.isEmpty()) {
    qWarning("apps: no app %s", qPrintable(key));
    return false;
  }
  // Through Explorer: the app gets the session's environment, not the shell's sandbox.
  const QString target = QStringLiteral("shell:AppsFolder\\") + parsing;
  const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"explorer.exe",
                                                              reinterpret_cast<LPCWSTR>(target.utf16()), nullptr, SW_SHOWNORMAL));
  qInfo("apps: launch %s%s", qPrintable(key), result > 32 ? "" : " failed");
  return result > 32;
}

QString DesktopEntries::appIdOf(HWND hwnd) {
  IPropertyStore* store = nullptr;
  QString id;
  if (SUCCEEDED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store)))) {
    PROPVARIANT value;
    PropVariantInit(&value);
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
      id = QString::fromWCharArray(value.pwszVal);
    PropVariantClear(&value);
    store->Release();
  }
  if (!id.isEmpty()) return id;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  wchar_t buf[MAX_PATH];
  DWORD size = MAX_PATH;
  if (QueryFullProcessImageNameW(process, 0, buf, &size)) id = programKey(QString::fromWCharArray(buf, int(size)));
  CloseHandle(process);
  return id;
}

QImage drawSvg(const QString& file, int edge) {
  QImageReader reader(file, "svg");
  reader.setScaledSize(QSize(edge, edge));
  return reader.read();
}

bool drawIconSheet(const QString& dir, const QString& png, const QColor& background) {
  constexpr int kColumns = 9, kIcon = 176, kGapX = 20, kGapY = 12;
  const QSize sheet(2560, 1440), content(1960, 1220);
  QList<QImage> icons;
  for (const QFileInfo& file : QDir(dir).entryInfoList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name))
    if (QImage icon = drawSvg(file.filePath(), kIcon); !icon.isNull()) icons << icon;
  if (icons.isEmpty()) return false;
  const int columns = qMin(kColumns, int(icons.size())), rows = int(icons.size() + kColumns - 1) / kColumns;
  QImage grid(columns * (kIcon + 2 * kGapX), rows * (kIcon + 2 * kGapY), QImage::Format_ARGB32_Premultiplied);
  grid.fill(background);
  {
    QPainter p(&grid);
    for (int i = 0; i < icons.size(); i++) p.drawImage(i % kColumns * (kIcon + 2 * kGapX) + kGapX, i / kColumns * (kIcon + 2 * kGapY) + kGapY, icons[i]);
  }
  if (grid.width() > content.width() || grid.height() > content.height()) grid = grid.scaled(content, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  QImage out(sheet, QImage::Format_RGB32);
  out.fill(background);
  QPainter(&out).drawImage((sheet.width() - grid.width()) / 2, (sheet.height() - grid.height()) / 2, grid);
  return out.save(png, "PNG");
}

// The shell's icon bitmap as an image. Its pixels are premultiplied BGRA, stored bottom
// up or top down depending on where the icon came from: GetDIBits asked for top-down
// rows gets them upright either way, alpha kept (QImage::fromHBITMAP flipped some and
// dropped the alpha of others).
QImage imageOfBitmap(HBITMAP bitmap) {
  BITMAP bm{};
  if (!GetObjectW(bitmap, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight == 0) return {};
  const int width = bm.bmWidth, height = qAbs(bm.bmHeight);
  QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height; // top down
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  HDC dc = GetDC(nullptr);
  const int rows = GetDIBits(dc, bitmap, 0, UINT(height), image.bits(), &info, DIB_RGB_COLORS);
  ReleaseDC(nullptr, dc);
  if (rows != height) return {};
  // An icon without an alpha channel (all zero) is opaque, not invisible.
  bool alpha = false;
  for (int y = 0; y < height && !alpha; y++) {
    const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for (int x = 0; x < width; x++)
      if (qAlpha(line[x])) {
        alpha = true;
        break;
      }
  }
  if (!alpha) {
    for (int y = 0; y < height; y++) {
      QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(y));
      for (int x = 0; x < width; x++) line[x] |= 0xff000000;
    }
  }
  return image;
}

QImage AppIconProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
  QString parsing, drawing;
  {
    QMutexLocker lock(&gNamesLock);
    parsing = gParsingNames.value(id.section(QLatin1Char('?'), 0, 0));
    if (id.contains(QLatin1String("?drawn="))) drawing = gDrawnIcons.value(id.section(QLatin1Char('?'), 0, 0));
  }
  QImage image;
  const int edge = requestedSize.width() > 0 ? qMax(requestedSize.width(), requestedSize.height()) : 96;
  if (!drawing.isEmpty()) image = drawSvg(drawing, edge);
  if (image.isNull() && !parsing.isEmpty()) {
    // Image providers run on a loader thread of their own.
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const QString path = QStringLiteral("shell:AppsFolder\\") + parsing;
    IShellItemImageFactory* factory = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr, IID_PPV_ARGS(&factory)))) {
      HBITMAP bitmap = nullptr;
      if (SUCCEEDED(factory->GetImage(SIZE{edge, edge}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap)) && bitmap) {
        image = imageOfBitmap(bitmap);
        DeleteObject(bitmap);
      }
      factory->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
  }
  if (!image.isNull() && requestedSize.width() > 0 && requestedSize.height() > 0 && requestedSize != image.size())
    image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  if (size) *size = image.size();
  return image;
}

void registerApps(DesktopEntries* entries) {
  qmlRegisterSingletonInstance("Quickshell", 0, 2, "DesktopEntries", entries);
  qmlRegisterUncreatableType<DesktopEntry>("Quickshell", 0, 2, "DesktopEntry", QStringLiteral("from DesktopEntries"));
}

} // namespace winakase::qs
