// C++/WinRT first: Qt's keyword macros must not reach its headers.
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.UserProfile.h>

#include "capture.h"

#include "commands.h"
#include "io.h"
#include "qr.h"
#include "wm/hotkeys.h"
#include "wm/wm.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QLocale>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QRasterWindow>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>

#include <functional>
#include <memory>
#include <thread>

#include <windows.h>
#include <dwmapi.h>

namespace winakase::qs::capture {
namespace {

using wm::screenName;

struct Target {
  QRect rect; // physical pixels of the desktop
  QString app;
};

struct Picked {
  QImage image;
  QString app;
  QColor color;
  QRect rect; // physical pixels of the desktop
};
using Done = std::function<void(const Picked&)>;

QRect toRect(const RECT& r) { return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }

// What a monitor shows, in its own pixels.
QImage grab(const QRect& rect) {
  HDC screen = GetDC(nullptr);
  HDC dc = CreateCompatibleDC(screen);
  BITMAPINFO info{};
  info.bmiHeader = {sizeof(BITMAPINFOHEADER), rect.width(), -rect.height(), 1, 32, BI_RGB, 0, 0, 0, 0, 0};
  void* bits = nullptr;
  HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  QImage image;
  if (bitmap) {
    HGDIOBJ old = SelectObject(dc, bitmap);
    if (BitBlt(dc, 0, 0, rect.width(), rect.height(), screen, rect.x(), rect.y(), SRCCOPY | CAPTUREBLT)) {
      GdiFlush();
      image = QImage(static_cast<const uchar*>(bits), rect.width(), rect.height(), QImage::Format_RGB32).copy();
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
  }
  DeleteDC(dc);
  ReleaseDC(nullptr, screen);
  return image;
}

// The windows one can click, front to back.
QList<Target> visibleWindows() {
  QHash<HWND, QString> known;
  if (auto* wm = wm::WindowManager::instance())
    for (const auto& w : wm->windows())
      if (!w.hiddenByUs) known.insert(w.hwnd, w.processName);
  struct Context {
    const QHash<HWND, QString>& known;
    QList<Target> found;
  } context{known, {}};
  EnumWindows([](HWND hwnd, LPARAM param) -> BOOL {
    auto* c = reinterpret_cast<Context*>(param);
    auto it = c->known.constFind(hwnd);
    RECT r{};
    if (it != c->known.cend() && IsWindowVisible(hwnd) && !IsIconic(hwnd) &&
        SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
      c->found.append({toRect(r), *it});
    return TRUE;
  }, reinterpret_cast<LPARAM>(&context));
  return context.found;
}

class Overlay;

struct Session {
  QList<Overlay*> overlays;
  QList<Target> windows;
  Done done;
  bool color = false;
  void finish(const Picked& picked);
};
Session* gSession = nullptr;

class Overlay : public QRasterWindow {
public:
  Overlay(QScreen* screen, const QRect& physical, QImage frozen): mPhysical(physical), mFrozen(std::move(frozen)) {
    setScreen(screen);
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setGeometry(screen->geometry());
    setCursor(Qt::CrossCursor);
    POINT p{};
    if (GetCursorPos(&p)) mAt = QPoint(p.x, p.y) - mPhysical.topLeft();
  }

  void place() {
    show();
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, mPhysical.x(), mPhysical.y(), mPhysical.width(), mPhysical.height(),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }
  bool hasPointer() const { return QRect(QPoint(), mPhysical.size()).contains(mAt); }
  void takeWhole() { take(QRect(QPoint(), mPhysical.size()), {}); }
  void takeHovered() {
    const Target t = hovered();
    take(t.rect, t.app);
  }

protected:
  void mouseMoveEvent(QMouseEvent* e) override {
    mAt = pixel(e->position());
    for (auto* o : std::as_const(gSession->overlays))
      if (o != this) o->leave();
    update();
  }
  void mousePressEvent(QMouseEvent* e) override {
    mAt = pixel(e->position());
    if (e->button() == Qt::LeftButton) mFrom = mAt, mPressed = true;
    else gSession->finish({});
  }
  void mouseReleaseEvent(QMouseEvent* e) override {
    if (!mPressed || e->button() != Qt::LeftButton) return;
    mPressed = false;
    mAt = pixel(e->position());
    if (gSession->color) {
      Picked picked;
      picked.color = mFrozen.pixelColor(clamped(mAt));
      gSession->finish(picked);
    } else if (dragged()) {
      const QRect r = selection();
      QString app;
      for (const Target& w : std::as_const(gSession->windows)) {
        if (!w.rect.contains(r.center() + mPhysical.topLeft())) continue;
        app = w.app;
        break;
      }
      take(r, app);
    } else {
      takeHovered(); // a click is the window under it, or else the monitor
    }
  }

  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    const qreal scale = devicePixelRatio();
    p.scale(1 / scale, 1 / scale); // the picture's own pixels from here on
    p.drawImage(QPoint(0, 0), mFrozen);
    if (gSession && gSession->color) {
      if (hasPointer()) drawLoupe(p, scale);
      return;
    }
    const QRect open = mPressed && dragged() ? selection() : hasPointer() ? hovered().rect : QRect();
    QPainterPath shade;
    shade.addRect(QRect(QPoint(), mPhysical.size()));
    if (!open.isEmpty()) {
      QPainterPath hole;
      hole.addRect(open);
      shade -= hole;
    }
    p.fillPath(shade, QColor(0, 0, 0, 110));
    if (open.isEmpty()) return;
    const int line = qMax(1, qRound(2 * scale));
    p.setPen(QPen(accent(), line, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawRect(QRectF(open).adjusted(line / 2.0, line / 2.0, -line / 2.0, -line / 2.0));
    label(p, scale, QStringLiteral("%1 x %2").arg(open.width()).arg(open.height()), mAt + QPoint(qRound(14 * scale), qRound(14 * scale)));
  }

private:
  static QColor accent() {
    const COLORREF c = wm::WindowManager::instance() ? wm::WindowManager::instance()->borderColor() : RGB(0x33, 0xcc, 0xff);
    return QColor(GetRValue(c), GetGValue(c), GetBValue(c));
  }
  QPoint pixel(QPointF logical) const { return (logical * devicePixelRatio()).toPoint(); }
  QPoint clamped(QPoint p) const { return QPoint(qBound(0, p.x(), mFrozen.width() - 1), qBound(0, p.y(), mFrozen.height() - 1)); }
  bool dragged() const { return qAbs(mAt.x() - mFrom.x()) > 4 || qAbs(mAt.y() - mFrom.y()) > 4; }
  QRect selection() const {
    const QPoint a = clamped(mFrom), b = clamped(mAt);
    return QRect(QPoint(qMin(a.x(), b.x()), qMin(a.y(), b.y())), QPoint(qMax(a.x(), b.x()), qMax(a.y(), b.y())));
  }
  // Under the pointer, in this monitor's pixels.
  Target hovered() const {
    for (const Target& w : std::as_const(gSession->windows))
      if (w.rect.contains(mAt + mPhysical.topLeft())) return {w.rect.translated(-mPhysical.topLeft()).intersected(mFrozen.rect()), w.app};
    return {mFrozen.rect(), {}};
  }
  void leave() {
    if (!hasPointer()) return;
    mAt = QPoint(-1, -1);
    update();
  }
  void take(const QRect& rect, const QString& app) {
    Picked picked;
    picked.image = mFrozen.copy(rect);
    picked.app = app;
    picked.rect = rect.translated(mPhysical.topLeft());
    gSession->finish(picked);
  }
  void label(QPainter& p, qreal scale, const QString& text, QPoint at) {
    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(qRound(13 * scale));
    p.setFont(font);
    QRect box = p.fontMetrics().boundingRect(text).adjusted(-qRound(8 * scale), -qRound(4 * scale), qRound(8 * scale), qRound(4 * scale));
    box.moveTopLeft(at);
    if (box.right() > mFrozen.width()) box.moveRight(at.x() - qRound(28 * scale));
    if (box.bottom() > mFrozen.height()) box.moveBottom(at.y() - qRound(28 * scale));
    p.fillRect(box, QColor(0, 0, 0, 200));
    p.setPen(Qt::white);
    p.drawText(box, Qt::AlignCenter, text);
  }
  // The pixels round the pointer, large, and the colour's code.
  void drawLoupe(QPainter& p, qreal scale) {
    constexpr int around = 7;
    const int cell = qRound(12 * scale), side = cell * (2 * around + 1);
    QPoint at = mAt + QPoint(qRound(24 * scale), qRound(24 * scale));
    if (at.x() + side > mFrozen.width()) at.setX(mAt.x() - side - qRound(24 * scale));
    if (at.y() + side + 2 * cell > mFrozen.height()) at.setY(mAt.y() - side - qRound(24 * scale) - 2 * cell);
    for (int y = -around; y <= around; y++)
      for (int x = -around; x <= around; x++) {
        const QPoint from = mAt + QPoint(x, y);
        p.fillRect(QRect(at + QPoint((x + around) * cell, (y + around) * cell), QSize(cell, cell)),
                   mFrozen.rect().contains(from) ? mFrozen.pixelColor(from) : QColor(Qt::black));
      }
    p.setPen(QPen(accent(), qMax(1, qRound(2 * scale))));
    p.drawRect(QRect(at, QSize(side, side)));
    p.setPen(QPen(Qt::white, qMax(1, qRound(scale))));
    p.drawRect(QRect(at + QPoint(around * cell, around * cell), QSize(cell, cell)));
    label(p, scale, mFrozen.pixelColor(clamped(mAt)).name().toUpper(), at + QPoint(0, side + qRound(6 * scale)));
  }

  QRect mPhysical;
  QImage mFrozen;
  QPoint mAt{-1, -1}, mFrom;
  bool mPressed = false;
};

void Session::finish(const Picked& picked) {
  // From a handler of one of these windows: they go once it has returned.
  if (gSession != this) return;
  if (auto* keys = wm::Hotkeys::instance()) keys->setGrab({});
  for (auto* o : std::as_const(overlays)) {
    o->hide();
    o->deleteLater();
  }
  const Done tell = done;
  QMetaObject::invokeMethod(qApp, [this, tell, picked] {
    if (gSession == this) gSession = nullptr;
    delete this;
    if (!picked.image.isNull() || picked.color.isValid()) tell(picked);
  }, Qt::QueuedConnection);
}

QHash<QString, QRect> monitorRects() {
  QHash<QString, QRect> rects;
  EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info))
      reinterpret_cast<QHash<QString, QRect>*>(param)->insert(screenName(QString::fromWCharArray(info.szDevice)), toRect(info.rcMonitor));
    return TRUE;
  }, reinterpret_cast<LPARAM>(&rects));
  return rects;
}

bool pick(bool color, Done done, QString& error) {
  auto* session = new Session;
  session->color = color;
  session->done = std::move(done);
  if (!color) session->windows = visibleWindows();
  const auto rects = monitorRects();
  for (QScreen* screen : QGuiApplication::screens()) {
    const QRect rect = rects.value(screenName(screen->name()));
    const QImage image = rect.isEmpty() ? QImage() : grab(rect);
    if (!image.isNull()) session->overlays << new Overlay(screen, rect, image);
  }
  if (session->overlays.isEmpty()) {
    delete session;
    error = QStringLiteral("the screen can't be read now (locked or disconnected?)");
    return false;
  }
  gSession = session;
  for (auto* o : std::as_const(session->overlays)) o->place();
  // The keys come through the hook: the window one works in keeps the focus.
  if (auto* keys = wm::Hotkeys::instance())
    keys->setGrab([](DWORD vk, quint8 mods) {
      if (!gSession) return;
      if (vk == VK_ESCAPE || vk == VK_SNAPSHOT || (vk == 'C' && mods)) return gSession->finish({});
      if (gSession->color) return;
      for (auto* o : std::as_const(gSession->overlays)) {
        if (!o->hasPointer()) continue;
        if (vk == VK_RETURN) return o->takeHovered();
        if (vk == 'A' && mods == wm::Ctrl) return o->takeWhole();
      }
    });
  return true;
}

// ---------------------------------------------------------------- text

// Windows' own recognition, in the languages the user reads. Each reads everything as its
// own letters, so one with a script of its own is believed when it finds enough of them.
QString recognize(const QImage& source) {
  using namespace winrt::Windows::Media::Ocr;
  using namespace winrt::Windows::Graphics::Imaging;
  const int most = int(OcrEngine::MaxImageDimension());
  QImage image = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  // It misses small letters: a screen's text is best at twice its size.
  const int longest = qMax(image.width(), image.height());
  const qreal factor = qMin(longest < 40 ? 4.0 : 2.0, qreal(most) / longest);
  image = image.scaled(QSize(qMax(1, int(image.width() * factor)), qMax(1, int(image.height() * factor))), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  // A margin: letters at the very edge are missed too.
  QImage framed(image.size() + QSize(40, 40), QImage::Format_ARGB32_Premultiplied);
  framed.fill(image.pixelColor(0, 0));
  if (framed.width() <= most && framed.height() <= most) {
    QPainter(&framed).drawImage(20, 20, image);
    image = framed;
  }
  winrt::Windows::Storage::Streams::Buffer buffer(uint32_t(image.sizeInBytes()));
  memcpy(buffer.data(), image.constBits(), size_t(image.sizeInBytes()));
  buffer.Length(uint32_t(image.sizeInBytes()));
  const auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(buffer, BitmapPixelFormat::Bgra8, image.width(), image.height(), BitmapAlphaMode::Premultiplied);

  QString latin;
  for (const auto& tag : winrt::Windows::System::UserProfile::GlobalizationPreferences::Languages()) {
    const auto engine = OcrEngine::TryCreateFromLanguage(winrt::Windows::Globalization::Language(tag));
    if (!engine) continue;
    QStringList lines;
    for (const auto& line : engine.RecognizeAsync(bitmap).get().Lines()) lines << QString::fromWCharArray(line.Text().c_str());
    const QString text = lines.join(QLatin1Char('\n'));
    int letters = 0, own = 0;
    for (const QChar c : text) {
      if (!c.isLetter()) continue;
      letters++;
      own += c.script() != QChar::Script_Latin;
    }
    if (own * 3 > letters) return text;
    if (latin.isEmpty()) latin = text;
  }
  return latin;
}

void readText(const QImage& image) {
  std::thread([image] {
    QString text, failed;
    try {
      winrt::init_apartment();
      text = recognize(image);
    } catch (const winrt::hresult_error& e) {
      failed = QString::fromWCharArray(e.message().c_str());
    }
    QMetaObject::invokeMethod(qApp, [text, failed] {
      if (!failed.isEmpty()) qWarning("capture: text recognition failed: %s", qPrintable(failed));
      if (text.trimmed().isEmpty()) {
        qInfo("capture: no text found");
        return;
      }
      QGuiApplication::clipboard()->setText(text);
      launchDetached({QStringLiteral("bash"), QStringLiteral("-c"),
                      QStringLiteral("omarchy-notification-send -g \U000f0d11 \"$(omarchy-i18n capture.textCopied)\"")});
    }, Qt::QueuedConnection);
  }).detach();
}

// A code may hold a password (Wi-Fi's does): it stays out of the clipboard's history and cloud.
void readCode(const QImage& image) {
  std::thread([image] {
    const QString said = qr::read(image);
    QMetaObject::invokeMethod(qApp, [said] {
      if (said.isEmpty()) {
        launchDetached({QStringLiteral("bash"), QStringLiteral("-c"),
                        QStringLiteral("omarchy-notification-send -g \U000f0432 -u critical \"$(omarchy-i18n capture.qrNone)\" \"$(omarchy-i18n capture.qrHelp)\"")});
        return;
      }
      auto* data = new QMimeData;
      data->setText(said);
      data->setData(QStringLiteral("application/x-qt-windows-mime;value=\"ExcludeClipboardContentFromMonitorProcessing\""), QByteArray(4, '\0'));
      QGuiApplication::clipboard()->setMimeData(data);
      launchDetached({QStringLiteral("bash"), QStringLiteral("-c"), QStringLiteral("omarchy-notification-send -g \U000f0432 \"$(omarchy-i18n capture.qrCopied)\"")});
    }, Qt::QueuedConnection);
  }).detach();
}

// ---------------------------------------------------------------- screenshot

void keep(const Picked& picked, bool copy, bool save) {
  if (copy) QGuiApplication::clipboard()->setImage(picked.image);
  QString dir = nativePath(qEnvironmentVariable("OMARCHY_SCREENSHOT_DIR", qEnvironmentVariable("OMASNAP_SCREENSHOT_DIR")));
  if (dir.isEmpty()) dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + QStringLiteral("/Screenshots");
  if (!save) return;
  QString app = picked.app.toLower();
  if (app.endsWith(QLatin1String(".exe"))) app.chop(4);
  app.replace(QRegularExpression(QStringLiteral("[^\\w-]+")), QStringLiteral("-"));
  const QString file = QStringLiteral("%1/screenshot-%2%3.png").arg(dir, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")),
                                                                  app.isEmpty() ? QString() : QLatin1Char('-') + app);
  if (!QDir().mkpath(dir) || !picked.image.save(file)) {
    launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("-u"), QStringLiteral("critical"),
                    QStringLiteral("Screenshot not saved"), QDir::toNativeSeparators(dir)});
    return;
  }
  const QString path = QDir::toNativeSeparators(file);
  launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("--image"), posixPath(file),
                  copy ? QStringLiteral("Screenshot saved and copied") : QStringLiteral("Screenshot saved"), QFileInfo(file).fileName(),
                  QStringLiteral("--action"), QStringLiteral("Open"), QStringLiteral("winakase-open"), path,
                  QStringLiteral("--action"), QStringLiteral("Edit"), QStringLiteral("winakase-open"), QStringLiteral("edit"), path});
}

// ---------------------------------------------------------------- recording

QPointer<QProcess> gRecorder, gWebcam;

void refreshIndicator() { launchDetached({QStringLiteral("omarchy-shell"), QStringLiteral("-q"), QStringLiteral("omarchy.indicators"), QStringLiteral("refresh")}); }

void endWebcam() {
  if (!gWebcam) return;
  gWebcam->closeWriteChannel();
  gWebcam = nullptr; // it deletes itself once it is gone
}

void recordPart(const QRect& rect, const QStringList& sounds) {
  if (gRecorder || rect.isEmpty()) return;
  QString dir = nativePath(qEnvironmentVariable("OMARCHY_SCREENRECORD_DIR"));
  if (dir.isEmpty()) dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
  const QString file = QStringLiteral("%1/screenrecording-%2.mp4").arg(dir, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")));
  const QString thumbnail = nativePath(qEnvironmentVariable("XDG_RUNTIME_DIR")) + QStringLiteral("/recording.png");
  const auto failed = [](const QString& why) {
    qWarning("capture: recording failed: %s", qPrintable(why));
    launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("-u"), QStringLiteral("critical"), QStringLiteral("Screen recording failed"), why});
  };
  if (!QDir().mkpath(dir)) return failed(QDir::toNativeSeparators(dir));
  QFile::remove(thumbnail);
  auto* process = new QProcess(qApp);
  gRecorder = process;
  process->setProgram(QCoreApplication::applicationFilePath());
  process->setArguments(QStringList{QStringLiteral("--record"), QDir::toNativeSeparators(file), QDir::toNativeSeparators(thumbnail), QString::number(rect.x()),
                                    QString::number(rect.y()), QString::number(rect.width()), QString::number(rect.height())} + sounds);
  auto clock = std::make_shared<QElapsedTimer>();
  QObject::connect(process, &QProcess::readyReadStandardOutput, process, [clock] {
    if (!clock->isValid()) clock->start(); // "recording"
  });
  QObject::connect(process, &QProcess::finished, process, [process, clock, file, thumbnail, failed](int code, QProcess::ExitStatus status) {
    gRecorder = nullptr;
    endWebcam();
    process->deleteLater();
    refreshIndicator();
    const QString said = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
    if (!said.isEmpty()) qInfo("capture: recorder: %s", qPrintable(said));
    if (code || status != QProcess::NormalExit) {
      if (!clock->isValid()) QFile::remove(file); // nothing in it
      return failed(said);
    }
    const qint64 seconds = clock->isValid() ? clock->elapsed() / 1000 : 0;
    const QString details = QStringLiteral("%1:%2, %3").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')).arg(QLocale::c().formattedDataSize(QFileInfo(file).size(), 1, QLocale::DataSizeSIFormat));
    launchDetached({QStringLiteral("omarchy-notification-send"), QStringLiteral("-t"), QStringLiteral("10000"), QStringLiteral("--image"), posixPath(thumbnail),
                    QStringLiteral("Screen recording saved"), details, QStringLiteral("--action"), QStringLiteral("Open"), QStringLiteral("winakase-open"), QDir::toNativeSeparators(file)});
  });
  QObject::connect(process, &QProcess::errorOccurred, process, [process, failed](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    gRecorder = nullptr;
    endWebcam();
    process->deleteLater();
    failed(process->errorString());
  });
  // The shell going away ends the recording properly, not in the middle of the file.
  QObject::connect(qApp, &QCoreApplication::aboutToQuit, process, [process] {
    process->disconnect();
    process->closeWriteChannel();
    process->waitForFinished(8000);
  });
  process->start();
  refreshIndicator();
}

// The camera first, then the recording: it would show the camera appear.
void recordWithWebcam(const QRect& rect, const QStringList& sounds, const QString& device, const QString& size) {
  if (gRecorder || gWebcam || rect.isEmpty()) return;
  auto* process = new QProcess(qApp);
  gWebcam = process;
  process->setProgram(QCoreApplication::applicationFilePath());
  process->setArguments({QStringLiteral("--webcam"), device, QString::number(rect.x()), QString::number(rect.y()), QString::number(rect.width()),
                         QString::number(rect.height()), size});
  auto begun = std::make_shared<bool>(false);
  const auto begin = [begun, rect, sounds] {
    if (*begun) return;
    *begun = true;
    recordPart(rect, sounds);
  };
  const auto failed = [begun, begin](const QString& why) { // told, and recorded without it, as Omarchy does
    qWarning("capture: webcam failed: %s", qPrintable(why));
    launchDetached({QStringLiteral("bash"), QStringLiteral("-c"),
                    QStringLiteral("omarchy-notification-send -u critical -t 3000 \"$(omarchy-i18n capture.noWebcam)\"")});
    begin();
  };
  QObject::connect(process, &QProcess::readyReadStandardOutput, process, [process, begin] {
    process->readAllStandardOutput(); // "ready"
    QTimer::singleShot(300, process, [process, begin] {
      if (gWebcam == process) begin(); // not put away meanwhile
    });
  });
  QObject::connect(process, &QProcess::finished, process, [process, failed](int code, QProcess::ExitStatus status) {
    process->deleteLater();
    const bool wanted = gWebcam == process;
    if (wanted) gWebcam = nullptr;
    if (wanted || code || status != QProcess::NormalExit) {
      const QString why = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
      if (wanted) failed(why);
      else qInfo("capture: webcam: %s", qPrintable(why));
    }
  });
  QObject::connect(process, &QProcess::errorOccurred, process, [process, failed](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    gWebcam = nullptr;
    process->deleteLater();
    failed(process->errorString());
  });
  QTimer::singleShot(10000, process, [process, begun] {
    if (!*begun && gWebcam == process) process->kill(); // a camera that gives no picture
  });
  QObject::connect(qApp, &QCoreApplication::aboutToQuit, process, [process] {
    process->disconnect();
    process->closeWriteChannel();
    if (!process->waitForFinished(2000)) process->kill();
  });
  process->start();
}

} // namespace

bool run(const QStringList& command, int& exitCode, QString& error) {
  const QString name = command.value(0);
  if (name == QLatin1String("omarchy-capture-screenrecording")) {
    const bool stop = command.contains(QStringLiteral("--stop-recording"));
    if (command.contains(QStringLiteral("--status")) || (stop && !gRecorder)) {
      exitCode = gRecorder ? 0 : 1;
      return true;
    }
    if (gRecorder) {
      gRecorder->write("\n");
      return true;
    }
    if (gWebcam) { // still starting
      endWebcam();
      return true;
    }
    if (gSession) {
      gSession->finish({});
      return true;
    }
    QStringList sounds;
    QString device = QStringLiteral("0"), size = QStringLiteral("medium");
    bool webcam = false;
    for (const QString& arg : command.mid(1)) {
      if (arg == QLatin1String("--with-desktop-audio")) sounds << QStringLiteral("desktop");
      else if (arg == QLatin1String("--with-microphone-audio")) sounds << QStringLiteral("microphone");
      else if (arg == QLatin1String("--with-webcam")) webcam = true;
      else if (arg.startsWith(QLatin1String("--webcam-device="))) device = arg.section(QLatin1Char('='), 1).remove(QStringLiteral("video"));
      else if (arg.startsWith(QLatin1String("--webcam-size="))) size = arg.section(QLatin1Char('='), 1);
      else if (arg != QLatin1String("--fullscreen")) error = arg + QStringLiteral(" is not supported on Windows");
    }
    if (size != QLatin1String("small") && size != QLatin1String("medium") && size != QLatin1String("large"))
      error = QStringLiteral("Invalid webcam size: %1 (expected small, medium, or large)").arg(size);
    if (!error.isEmpty()) return true;
    const auto start = [sounds, webcam, device, size](const QRect& rect) {
      if (webcam) recordWithWebcam(rect, sounds, device, size);
      else recordPart(rect, sounds);
    };
    if (command.contains(QStringLiteral("--fullscreen"))) {
      auto* wm = wm::WindowManager::instance();
      const auto part = qEnvironmentVariable("WINAKASE_RECORD_AREA").split(QLatin1Char(',')); // for tests
      if (part.size() == 4) start(QRect(part[0].toInt(), part[1].toInt(), part[2].toInt(), part[3].toInt()));
      else if (wm && !wm->monitors().isEmpty()) start(monitorRects().value(wm->monitors()[wm->focusedMonitor()].name));
      return true;
    }
    pick(false, [start](const Picked& p) { start(p.rect); }, error);
    return true;
  }
  if (name == QLatin1String("omarchy-capture-webcam-resize")) {
    static const QStringList sizes{QStringLiteral("smaller"), QStringLiteral("larger"), QStringLiteral("reset"),
                                   QStringLiteral("small"), QStringLiteral("medium"), QStringLiteral("large")};
    if (command.size() != 2 || !sizes.contains(command[1])) error = QStringLiteral("Usage: omarchy-capture-webcam-resize <smaller|larger|reset|small|medium|large>");
    else if (gWebcam) gWebcam->write(command[1].toLatin1() + '\n');
    return true;
  }
  const bool shot = name == QLatin1String("omarchy-capture-screenshot"), text = name == QLatin1String("omarchy-capture-text"),
             code = name == QLatin1String("omarchy-capture-qr");
  if (!shot && !text && !code && name != QLatin1String("omarchy-capture-color")) return false;
  if (gSession) {
    gSession->finish({});
    return true;
  }
  if (code) {
    pick(false, [](const Picked& p) { readCode(p.image); }, error);
    return true;
  }
  if (text) {
    pick(false, [](const Picked& p) { readText(p.image); }, error);
    return true;
  }
  if (!shot) {
    pick(true, [](const Picked& p) { QGuiApplication::clipboard()->setText(p.color.name().toUpper()); }, error);
    return true;
  }
  const bool onlyCopy = command.contains(QStringLiteral("copy")), onlySave = command.contains(QStringLiteral("save"));
  for (const QString& arg : command.mid(1)) {
    static const QStringList known{QStringLiteral("copy"), QStringLiteral("save"), QStringLiteral("slurp"), QStringLiteral("smart"),
                                   QStringLiteral("region"), QStringLiteral("windows"), QStringLiteral("fullscreen")};
    if (!known.contains(arg)) error = arg + QStringLiteral(" is not supported on Windows");
  }
  if (!error.isEmpty()) return true;
  const auto done = [onlyCopy, onlySave](const Picked& p) { keep(p, !onlySave, !onlyCopy); };
  if (command.contains(QStringLiteral("fullscreen"))) {
    auto* wm = wm::WindowManager::instance();
    const auto rects = monitorRects();
    Picked picked;
    if (wm && !wm->monitors().isEmpty()) picked.image = grab(rects.value(wm->monitors()[wm->focusedMonitor()].name));
    if (picked.image.isNull()) error = QStringLiteral("the screen can't be read now (locked or disconnected?)");
    else done(picked);
    return true;
  }
  pick(false, done, error);
  return true;
}

} // namespace winakase::qs::capture
