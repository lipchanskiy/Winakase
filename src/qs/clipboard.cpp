#include "clipboard.h"

#include "io.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QBuffer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QPointer>
#include <QTimer>

#include <atomic>
#include <thread>

#include <windows.h>

namespace winakase::qs::clipboard {
namespace {

constexpr qsizetype kLongest = 4 * 1024 * 1024; // characters; a history isn't for whole databases

bool forbidden() {
  DWORD allowed = 1, size = sizeof(allowed);
  return RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"AllowClipboardHistory", RRF_RT_REG_DWORD, nullptr,
                      &allowed, &size) == ERROR_SUCCESS && !allowed;
}

// The marks Windows documents for this, and the older one of password managers.
bool secret() {
  static const UINT excluded = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
  static const UINT ignored = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
  static const UINT history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
  if (IsClipboardFormatAvailable(excluded) || IsClipboardFormatAvailable(ignored)) return true;
  if (!IsClipboardFormatAvailable(history)) return false;
  bool out = true; // unreadable: better not kept
  if (OpenClipboard(nullptr)) {
    if (HANDLE data = GetClipboardData(history))
      if (const auto* value = static_cast<const DWORD*>(GlobalLock(data))) {
        out = GlobalSize(data) < sizeof(DWORD) || !*value;
        GlobalUnlock(data);
      }
    CloseClipboard();
  }
  return out;
}

QByteArray json(const QJsonObject& object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

// As emit_image in capture.sh: the picture under its hash, and the file's inode as Git's
// bash sees it, by which the history later knows its own files.
QByteArray keepPicture(const QImage& image, const QString& dir, const QString& when) {
  static std::atomic<qint64> generation{QDateTime::currentMSecsSinceEpoch()};
  QByteArray png;
  QBuffer buffer(&png);
  buffer.open(QIODevice::WriteOnly);
  if (!image.save(&buffer, "PNG") || !QDir().mkpath(dir)) return {};
  const QString path = dir + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(png, QCryptographicHash::Sha256).toHex()) + QStringLiteral(".png");
  if (!QFile::exists(path)) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(png) != png.size()) return {};
  }
  QString inode;
  HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
  if (handle != INVALID_HANDLE_VALUE) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(handle, &info)) inode = QString::number((quint64(info.nFileIndexHigh) << 32) | info.nFileIndexLow);
    CloseHandle(handle);
  }
  return json({{QStringLiteral("type"), QStringLiteral("image")}, {QStringLiteral("mime"), QStringLiteral("image/png")},
               {QStringLiteral("path"), posixPath(path)}, {QStringLiteral("inode"), inode}, {QStringLiteral("gen"), ++generation},
               {QStringLiteral("capturedAt"), when}});
}

// Text wins where both are: a spreadsheet's cells come with a
// picture of themselves.
void read(QObject* owner, const QString& kind, const std::function<void(const QByteArray&)>& line) {
  if (forbidden()) return;
  const QMimeData* data = QGuiApplication::clipboard()->mimeData();
  if (!data) return;
  const bool text = data->hasText() && !data->hasUrls(), image = !text && data->hasImage();
  if (kind.startsWith(QLatin1String("image")) ? !image : !text) return;
  if (secret()) return line(R"({"type":"sensitive"})");
  if (text) {
    const QString copied = data->text();
    if (!copied.isEmpty() && copied.size() <= kLongest)
      line(json({{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), copied}}));
    return;
  }
  const QImage picture = qvariant_cast<QImage>(data->imageData());
  if (picture.isNull()) return;
  const QString dir = nativePath(qEnvironmentVariable("HOME")) + QStringLiteral("/.local/state/omarchy/clipboard-images");
  const QString when = QLocale::c().toString(QDateTime::currentDateTime(), QStringLiteral("dddd HH:mm"));
  std::thread([picture, dir, when, line, to = QPointer<QObject>(owner)] {
    const QByteArray out = keepPicture(picture, dir, when);
    QMetaObject::invokeMethod(qApp, [out, line, to] {
      if (to && !out.isEmpty()) line(out);
    }, Qt::QueuedConnection);
  }).detach();
}

} // namespace

void watch(QObject* owner, const QString& kind, std::function<void(const QByteArray&)> line) {
  // An app puts its formats on one by one, each a change: read once they are all there.
  auto* settle = new QTimer(owner);
  settle->setSingleShot(true);
  settle->setInterval(120);
  QObject::connect(settle, &QTimer::timeout, owner, [owner, kind, line] { read(owner, kind, line); });
  QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, settle, qOverload<>(&QTimer::start));
}

void current(QObject* owner, std::function<void(const QByteArray&)> line) { read(owner, QStringLiteral("text"), line); }

} // namespace winakase::qs::clipboard
