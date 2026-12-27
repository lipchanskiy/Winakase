#include "screensaver.h"

#include "commands.h"
#include "fonts.h"
#include "io.h"
#include "wm/hotkeys.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPointer>
#include <QRandomGenerator>
#include <QRasterWindow>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>
#include <QtMath>

#include <memory>
#include <vector>

#include <winrt/base.h>

#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <powrprof.h>
#include <shellapi.h>

namespace winakase::qs::screensaver {
namespace {

QString gHome, gOmarchy;

QByteArray read(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString brandingFile(const char* name) { return gHome + QStringLiteral("/.config/omarchy/branding/") + QLatin1String(name); }

struct Palette {
  QColor back{0x0b, 0x0b, 0x0f}, from{0x7a, 0xa2, 0xf7}, to{0xbb, 0x9a, 0xf7}, bright{Qt::white};
};

Palette themePalette() {
  Palette p;
  const QString toml = QString::fromUtf8(read(gHome + QStringLiteral("/.local/state/omarchy/current/theme/colors.toml")));
  const auto color = [&toml](const char* name) {
    const QRegularExpression line(QStringLiteral(R"re(^\s*%1\s*=\s*"(#[0-9a-fA-F]{6})")re").arg(QLatin1String(name)), QRegularExpression::MultilineOption);
    const auto m = line.match(toml);
    return m.hasMatch() ? QColor(m.captured(1)) : QColor();
  };
  // Dark in a light theme too: a white screen in an empty room is no rest.
  if (const QColor c = color("background"); c.isValid() && c.lightnessF() < 0.35) p.back = c.darker(150);
  if (const QColor c = color("accent"); c.isValid()) p.from = p.to = c;
  for (const char* name : {"color5", "color6", "color4", "color2"})
    if (const QColor c = color(name); c.isValid() && c != p.from) {
      p.to = c;
      break;
    }
  for (QColor* c : {&p.from, &p.to})
    if (c->lightnessF() < 0.4) *c = QColor::fromHslF(c->hslHueF() < 0 ? 0 : c->hslHueF(), c->hslSaturationF(), 0.6f);
  return p;
}

enum Effect { Rain, Slide, Scatter, Expand, Decrypt, Sweep, Matrix, Spiral, Wave, Print, Fall, Glow, EffectCount };
constexpr const char* kNames[EffectCount] = {"rain", "slide", "scatter", "expand", "decrypt", "sweep", "matrix", "spiral", "wave", "print", "fall", "glow"};

double easeOut(double x) { return 1 - std::pow(1 - x, 3); }

// One effect with the text on a canvas: every picture of it follows from the time alone.
class Scene {
public:
  static constexpr double kIn = 5.5, kHold = 5, kOut = 1.2; // seconds

  Scene(const QString& text, QSize canvas, const Palette& palette, Effect effect, quint32 seed)
      : mCanvas(canvas), mPalette(palette), mEffect(effect), mRandom(seed) {
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString& line : lines)
      while (!line.isEmpty() && line.back().isSpace()) line.chop(1);
    while (!lines.isEmpty() && lines.first().isEmpty()) lines.removeFirst();
    while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    int columns = 1;
    for (const QString& line : lines) columns = qMax(columns, int(line.size()));
    const int rows = qMax(1, int(lines.size()));
    const int width = qBound(4, qMin(int(canvas.width() * 0.62 / columns), int(canvas.height() * 0.6 / rows / 2)), 26);
    mCell = QSize(width, width * 2);
    mOrigin = QPoint((canvas.width() - columns * width) / 2, (canvas.height() - rows * width * 2) / 2);
    mColumns = columns;
    mRows = rows;
    mFont = QFont(fonts::monospace());
    mFont.setPixelSize(qMax(5, int(width * 1.62)));
    for (int y = 0; y < lines.size(); y++)
      for (int x = 0; x < lines[y].size(); x++)
        if (!lines[y][x].isSpace()) mGlyphs.push_back({lines[y][x], x, y, mRandom.generateDouble(), mRandom.generateDouble(), mRandom.generateDouble()});
  }

  bool over(double t) const { return t >= kIn + kHold + kOut; }

  void paint(QPainter& p, double t) {
    p.fillRect(QRect(QPoint(), mCanvas), mPalette.back);
    p.setOpacity(t > kIn + kHold ? qBound(0.0, 1 - (t - kIn - kHold) / kOut, 1.0) : 1.0);
    if (mEffect == Matrix && t < kIn) paintStreams(p, t);
    for (const Glyph& g : mGlyphs) {
      QPointF at = mOrigin + QPointF(g.x * mCell.width(), g.y * mCell.height());
      QChar shown = g.c;
      double heat = 0; // 1: at its brightest, 0: its own colour
      if (!place(g, t, at, shown, heat)) continue;
      drawGlyph(p, at, shown, double(g.x) / mColumns, heat);
    }
    p.setOpacity(1);
  }

private:
  struct Glyph {
    QChar c;
    int x, y;
    double a, b, d; // chance, fixed for the glyph
  };

  // Where a glyph is at `t`, what it shows, how bright. False: not on the screen yet.
  bool place(const Glyph& g, double t, QPointF& at, QChar& shown, double& heat) {
    if (t >= kIn) {
      // At rest a gleam runs over the text once.
      const double gleam = (t - kIn - 1) / 1.6 * 1.4 - 0.2, off = double(g.x + g.y) / (mColumns + mRows) - gleam;
      heat = qMax(0.0, 1 - std::abs(off) * 14) * 0.8;
      return true;
    }
    const double w = mCanvas.width(), h = mCanvas.height(), column = double(g.x) / mColumns, row = double(g.y) / mRows;
    const auto part = [t](double delay, double length) { return qBound(0.0, (t - delay) / length, 1.0); };
    const auto from = [&at](QPointF start, double k) { at = start + (at - start) * k; };
    double k = 1;
    switch (mEffect) {
    case Rain:
      k = part((1 - row) * 1.6 + g.a * 2.2, 1.1);
      if (k <= 0) return false;
      from(QPointF(at.x(), -mCell.height()), k * k);
      if (k < 1 && !block(g.c)) shown = QLatin1Char('|');
      break;
    case Slide:
      k = easeOut(part(row * 1.4 + column * (g.y % 2 ? 1.2 : -1.2) + 1.2, 1.7));
      if (k <= 0) return false;
      from(QPointF(g.y % 2 ? w + g.x * mCell.width() : -(mColumns - g.x) * mCell.width(), at.y()), k);
      break;
    case Scatter:
      k = easeOut(part(0.8 + g.d * 1.2, 3));
      from(QPointF(g.a * w, g.b * h), k);
      break;
    case Expand:
      k = easeOut(part(0.3 + g.d * 0.6, 3.2));
      if (t < 0.3) return false;
      from(QPointF(w / 2, h / 2), k);
      break;
    case Decrypt:
      if (t < g.b * 1.5) return false;
      k = part(1.8 + g.a * 3, 0.5);
      if (k < 1 && t < 1.8 + g.a * 3) shown = symbol(g, t);
      break;
    case Sweep: {
      const double head = t / (kIn - 0.8) * 1.15 - 0.05, behind = head - (g.y % 2 ? 1 - column : column);
      if (behind < 0) return false;
      k = qMin(1.0, behind * 6);
      break;
    }
    case Matrix:
      k = part(2.2 + g.a * 2.4, 0.7);
      if (t < 2.2 + g.a * 2.4) return false;
      if (k < 0.6) shown = symbol(g, t);
      break;
    case Spiral: {
      k = easeOut(part(g.d * 1.3, 3.8));
      const double turn = (1 - k) * 5 + g.a * 6.28 * (1 - k), away = (1 - k) * std::hypot(w, h) * 0.55;
      at += QPointF(std::cos(turn), std::sin(turn)) * away;
      break;
    }
    case Wave:
      k = part(column * 1.8, 1.2);
      if (k <= 0) return false;
      at.ry() += std::sin(t * 4 - column * 9) * mCell.height() * 1.6 * (1 - part(2.6 + column * 1.2, 1.4));
      k = 0.5 + 0.5 * k * (1 - 0.6 * (std::sin(t * 4 - column * 9) + 1) / 2 * (1 - part(2.6 + column * 1.2, 1.4)));
      break;
    case Print: {
      const double done = t / (kIn - 0.6) * mColumns * mRows, own = g.y * mColumns + g.x;
      if (own > done) return false;
      k = qMin(1.0, (done - own) / mColumns);
      break;
    }
    case Fall: {
      k = part(0.2 + row * 0.9 + g.a * 0.7, 2.6);
      if (k <= 0) return false;
      // It lands and bounces.
      double y = k * 2.75, up;
      if (y < 1) up = 1 - y * y;
      else if (y < 2) up = 0.25 - (y - 1.5) * (y - 1.5);
      else up = qMax(0.0, 0.0625 - (y - 2.25) * (y - 2.25)) * 0.8;
      at.ry() -= up * (at.y() + mCell.height());
      break;
    }
    case Glow:
    default:
      k = part(std::hypot(column - 0.5, (row - 0.5) * 0.5) * 5 + g.a * 0.6, 1.3);
      if (k <= 0) return false;
      break;
    }
    heat = 1 - k;
    return true;
  }

  static bool block(QChar c) { return c.unicode() >= 0x2580 && c.unicode() <= 0x259f; }

  QChar symbol(const Glyph& g, double t) const {
    static const QString symbols = QStringLiteral("0123456789ABCDEF<>/\\|=+*#%&$?!:;{}[]");
    return symbols[int(quint32(g.a * 65536 + g.x * 31 + g.y * 17 + int(t * 14) * 7) % quint32(symbols.size()))];
  }

  void paintStreams(QPainter& p, double t) {
    const int columns = mCanvas.width() / mCell.width() + 1, rows = mCanvas.height() / mCell.height() + 1;
    if (mStreams.empty())
      for (int i = 0; i < columns; i++) mStreams.push_back({mRandom.generateDouble(), mRandom.generateDouble()});
    const double fade = p.opacity() * qBound(0.0, (kIn - t) / 1.6, 1.0);
    for (int x = 0; x < columns; x++) {
      const double head = (t - mStreams[x].first * 2.5) * (12 + mStreams[x].second * 22);
      for (int back = 0; back < 14; back++) {
        const int y = int(head) - back;
        if (y < 0 || y >= rows) continue;
        p.setOpacity(fade * (1 - back / 14.0));
        drawGlyph(p, QPointF(x * mCell.width(), y * mCell.height()), symbol({{}, x, y * 3, mStreams[x].second, 0, 0}, t), double(x) / columns, back ? 0 : 1);
      }
    }
    p.setOpacity(1);
  }

  void drawGlyph(QPainter& p, QPointF at, QChar c, double across, double heat) {
    const int hue = qBound(0, int(across * 24), 23), bright = qBound(0, int(heat * 8), 8);
    QPixmap& picture = mPictures[quint32(c.unicode()) << 16 | quint32(hue) << 8 | quint32(bright)];
    if (picture.isNull()) {
      const auto mix = [](const QColor& a, const QColor& b, double k) {
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * k), float(a.greenF() + (b.greenF() - a.greenF()) * k), float(a.blueF() + (b.blueF() - a.blueF()) * k));
      };
      const QColor color = mix(mix(mPalette.from, mPalette.to, hue / 23.0), mPalette.bright, bright / 8.0 * 0.85);
      const double scale = p.device()->devicePixelRatioF();
      picture = QPixmap(mCell * scale);
      picture.setDevicePixelRatio(scale);
      picture.fill(Qt::transparent);
      QPainter g(&picture);
      const int w = mCell.width(), h = mCell.height();
      // The blocks logos are made of, to the edge of the cell so that they join.
      if (c.unicode() == 0x2588) g.fillRect(0, 0, w, h, color);
      else if (c.unicode() == 0x2580) g.fillRect(0, 0, w, h / 2, color);
      else if (c.unicode() == 0x2584) g.fillRect(0, h / 2, w, h - h / 2, color);
      else {
        g.setRenderHint(QPainter::TextAntialiasing);
        g.setFont(mFont);
        g.setPen(color);
        g.drawText(QRect(-w, 0, w * 3, h), Qt::AlignCenter, QString(c));
      }
    }
    p.drawPixmap(QPointF(qRound(at.x()), qRound(at.y())), picture);
  }

  QSize mCanvas, mCell;
  QPoint mOrigin;
  int mColumns = 1, mRows = 1;
  Palette mPalette;
  Effect mEffect;
  QRandomGenerator mRandom;
  QFont mFont;
  std::vector<Glyph> mGlyphs;
  std::vector<std::pair<double, double>> mStreams;
  QHash<quint32, QPixmap> mPictures;
};

class Window : public QRasterWindow {
public:
  Window(QScreen* screen, const QString& text, const Palette& palette) : mText(text), mPalette(palette) {
    setTitle(QStringLiteral("winakase-screensaver"));
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setCursor(Qt::BlankCursor);
    setScreen(screen);
    setGeometry(screen->geometry());
  }
  void advance() {
    if (mRest) return;
    if (!mScene || mScene->over(mClock.elapsed() / 1000.0)) next();
    update();
  }
  void rest() { // black, for a screen nobody has looked at in a long while
    mRest = true;
    update();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    if (mRest || !mScene) p.fillRect(QRect(QPoint(), size()), mRest ? QColor(Qt::black) : mPalette.back);
    else mScene->paint(p, mClock.elapsed() / 1000.0);
  }

private:
  void next() {
    int effect = QRandomGenerator::global()->bounded(int(EffectCount));
    if (effect == mLast) effect = (effect + 1) % EffectCount;
    mLast = effect;
    mScene = std::make_unique<Scene>(mText, size(), mPalette, Effect(effect), QRandomGenerator::global()->generate());
    mClock.restart();
  }

  QString mText;
  Palette mPalette;
  std::unique_ptr<Scene> mScene;
  QElapsedTimer mClock;
  int mLast = -1;
  bool mRest = false;
};

struct Running {
  std::vector<std::unique_ptr<Window>> windows;
  QTimer frames;
  QElapsedTimer since;
  DWORD input = 0;
};
std::unique_ptr<Running> gRunning;

DWORD lastInput() {
  LASTINPUTINFO info{sizeof(info), 0};
  GetLastInputInfo(&info);
  return info.dwTime;
}

bool locked() {
  const HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (!desk) return true;
  wchar_t name[64] = {};
  DWORD size = 0;
  const bool own = GetUserObjectInformationW(desk, UOI_NAME, name, sizeof(name), &size) && _wcsicmp(name, L"Default") == 0;
  CloseDesktop(desk);
  return !own;
}

// Not every player asks for the screen to stay on: whatever is heard counts as well, and so
// does a quiet minute after it.
bool soundPlays() {
  static ULONGLONG heard = 0;
  winrt::com_ptr<IMMDeviceEnumerator> devices;
  winrt::com_ptr<IMMDevice> device;
  winrt::com_ptr<IAudioMeterInformation> meter;
  float peak = 0;
  if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(devices.put()))) &&
      SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, device.put())) &&
      SUCCEEDED(device->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, meter.put_void())) &&
      SUCCEEDED(meter->GetPeakValue(&peak)) && peak > 0.0001f)
    heard = GetTickCount64();
  return heard && GetTickCount64() - heard < 60000;
}

// A film, a call or a presentation keeps the screen on; a game has it for itself.
bool screenInUse() {
  ULONG state = 0;
  if (CallNtPowerInformation(SystemExecutionState, nullptr, 0, &state, sizeof(state)) == 0 && (state & ES_DISPLAY_REQUIRED)) return true;
  QUERY_USER_NOTIFICATION_STATE now{};
  return SUCCEEDED(SHQueryUserNotificationState(&now)) && (now == QUNS_BUSY || now == QUNS_RUNNING_D3D_FULL_SCREEN || now == QUNS_PRESENTATION_MODE);
}

bool switchedOff() { return QFileInfo::exists(gHome + QStringLiteral("/.local/state/omarchy/toggles/screensaver-off")); }

int idleSeconds() {
  const QJsonValue value = QJsonDocument::fromJson(read(gHome + QStringLiteral("/.config/omarchy/shell.json"))).object()
                               .value(QStringLiteral("idle")).toObject().value(QStringLiteral("screensaver"));
  // 150 is what Omarchy's file comes with, not anyone's choice: too soon for a desk where one reads.
  const int seconds = value.isDouble() && value.toDouble() >= 0 ? value.toInt() : 150;
  return seconds == 150 ? 300 : seconds;
}

void tick() {
  if (!gRunning) return;
  const DWORD input = lastInput();
  // The key or click that started it is still on its way up.
  if (gRunning->since.elapsed() < 700) gRunning->input = input;
  if (input != gRunning->input || locked()) return stop();
  if (gRunning->since.elapsed() > 30 * 60 * 1000 && gRunning->frames.interval() != 500) {
    gRunning->frames.setInterval(500);
    for (const auto& window : gRunning->windows) window->rest();
  }
  for (const auto& window : gRunning->windows) window->advance();
}

} // namespace

bool running() { return bool(gRunning); }

bool start(bool force) {
  if (gRunning || locked() || (!force && switchedOff())) return false;
  QString text = QString::fromUtf8(read(brandingFile("screensaver.txt")));
  if (text.trimmed().isEmpty()) text = QString::fromUtf8(read(gOmarchy + QStringLiteral("/logo.txt")));
  if (text.trimmed().isEmpty()) return false;
  const Palette palette = themePalette();
  gRunning = std::make_unique<Running>();
  gRunning->input = lastInput();
  gRunning->since.start();
  for (QScreen* screen : QGuiApplication::screens()) {
    gRunning->windows.push_back(std::make_unique<Window>(screen, text, palette));
    gRunning->windows.back()->show();
  }
  // The keys that end it aren't typed into the window under it.
  if (auto* hotkeys = wm::Hotkeys::instance()) hotkeys->setGrab([](DWORD, quint8) { stop(); });
  QObject::connect(&gRunning->frames, &QTimer::timeout, qApp, &tick);
  gRunning->frames.start(33);
  qInfo("screensaver: on %d screens", int(gRunning->windows.size()));
  return true;
}

void stop() {
  if (!gRunning) return;
  if (auto* hotkeys = wm::Hotkeys::instance()) hotkeys->setGrab({});
  gRunning->frames.stop();
  // Not from under its own timer or window.
  QTimer::singleShot(0, qApp, [over = std::shared_ptr<Running>(std::move(gRunning))] {});
  qInfo("screensaver: ended");
}

void follow(const QString& home, const QString& omarchy) {
  gHome = home;
  gOmarchy = omarchy;
  // Omarchy's installer puts them there, for the menu's Appearance > Branding.
  QDir().mkpath(home + QStringLiteral("/.config/omarchy/branding"));
  if (!QFileInfo::exists(brandingFile("screensaver.txt"))) QFile::copy(omarchy + QStringLiteral("/logo.txt"), brandingFile("screensaver.txt"));
  if (!QFileInfo::exists(brandingFile("about.txt"))) QFile::copy(omarchy + QStringLiteral("/icon.txt"), brandingFile("about.txt"));
  if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
  auto* timer = new QTimer(qApp);
  QObject::connect(timer, &QTimer::timeout, qApp, [] {
    const DWORD idle = (GetTickCount() - lastInput()) / 1000;
    if (gRunning || idle < 10 || GetSystemMetrics(SM_REMOTESESSION)) return; // no animations over the network
    const bool sound = soundPlays(); // asked each time: it remembers
    const int after = idleSeconds();
    if (after == 0 || idle < DWORD(after) || switchedOff() || sound || screenInUse()) return;
    start(false);
  });
  timer->start(5000);
}

int savePictures(const QString& text, const QString& dir) {
  int saved = 0;
  for (int effect = 0; effect < EffectCount; effect++) {
    Scene scene(text, QSize(1280, 720), Palette(), Effect(effect), 7);
    for (const double t : {2.0, 3.2, 9.5}) {
      QImage image(1280, 720, QImage::Format_ARGB32_Premultiplied);
      {
        QPainter p(&image);
        scene.paint(p, t);
      }
      saved += image.save(QStringLiteral("%1/%2-%3.png").arg(dir, QLatin1String(kNames[effect])).arg(int(t * 10)));
    }
  }
  return saved;
}

// The rules are omarchy-transcode-ascii's: a picture with transparency is read by it, any
// other by its dark parts; the empty border goes; 2x4 dots or 1x2 blocks to a character.
bool transcode(const QStringList& args, QString& out, QString& error) {
  int width = 80, height = 26, threshold = 50;
  bool braille = true, invert = false, trim = true;
  QStringList files;
  for (qsizetype i = 0; i < args.size(); i++) {
    const QString& arg = args[i];
    const auto value = [&] { return args.value(++i); };
    if (arg == QLatin1String("--width") || arg == QLatin1String("-w")) width = value().toInt();
    else if (arg == QLatin1String("--height") || arg == QLatin1String("-H")) height = value().toInt();
    else if (arg == QLatin1String("--threshold") || arg == QLatin1String("-t")) threshold = value().toInt();
    else if (arg == QLatin1String("--mode") || arg == QLatin1String("-m")) {
      const QString mode = value();
      if (mode != QLatin1String("braille") && mode != QLatin1String("block")) {
        error = QStringLiteral("Invalid mode: %1 (expected braille or block)").arg(mode);
        return false;
      }
      braille = mode == QLatin1String("braille");
    } else if (arg == QLatin1String("--invert")) invert = true;
    else if (arg == QLatin1String("--no-trim")) trim = false;
    else if (arg.startsWith(QLatin1Char('-'))) {
      error = QStringLiteral("Unknown option: ") + arg;
      return false;
    } else files << arg;
  }
  if (files.size() != 2 || width < 1 || height < 1 || width > 1000 || height > 1000) {
    error = QStringLiteral("Usage: omarchy-transcode-ascii <input-image.svg|png> <output-path> [--width <columns>] [--height <rows>] "
                           "[--mode <braille|block>] [--threshold <percent>] [--invert] [--no-trim]");
    return false;
  }
  QImageReader reader(nativePath(files[0]));
  reader.setAutoTransform(true);
  if (reader.format().startsWith("svg") && !reader.size().isEmpty()) reader.setScaledSize(reader.size().scaled(1600, 1600, Qt::KeepAspectRatio));
  QImage image = reader.read().convertToFormat(QImage::Format_ARGB32);
  if (image.isNull()) {
    error = QStringLiteral("Unable to read logo image: ") + files[0];
    return false;
  }
  int least = 255, most = 0;
  for (int y = 0; y < image.height(); y++)
    for (int x = 0; x < image.width(); x++) {
      const int a = qAlpha(reinterpret_cast<const QRgb*>(image.constScanLine(y))[x]);
      least = qMin(least, a);
      most = qMax(most, a);
    }
  const bool byAlpha = least < 255 && most > least;
  QImage ink(image.size(), QImage::Format_Grayscale8); // 255: the logo
  QRect used;
  for (int y = 0; y < image.height(); y++)
    for (int x = 0; x < image.width(); x++) {
      const QRgb c = reinterpret_cast<const QRgb*>(image.constScanLine(y))[x];
      const int v = byAlpha ? (invert ? 255 - qAlpha(c) : qAlpha(c)) : (invert ? qGray(c) : 255 - qGray(c));
      ink.scanLine(y)[x] = uchar(v);
      if (v > 0) used |= QRect(x, y, 1, 1);
    }
  if (trim && !used.isEmpty()) ink = ink.copy(used);
  const int dotsX = braille ? 2 : 1, dotsY = braille ? 4 : 2;
  ink = ink.scaled(width * dotsX, height * dotsY, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
  const auto dot = [&](int x, int y) { return x < ink.width() && y < ink.height() && ink.constScanLine(y)[x] * 100 > threshold * 255; };
  static constexpr int bits[4][2] = {{1, 8}, {2, 16}, {4, 32}, {64, 128}};
  QStringList lines;
  for (int y = 0; y < ink.height(); y += dotsY) {
    QString line;
    for (int x = 0; x < ink.width(); x += dotsX) {
      if (braille) {
        int code = 0;
        for (int dy = 0; dy < 4; dy++)
          for (int dx = 0; dx < 2; dx++)
            if (dot(x + dx, y + dy)) code += bits[dy][dx];
        line += code ? QChar(0x2800 + code) : QLatin1Char(' ');
      } else {
        const bool top = dot(x, y), bottom = dot(x, y + 1);
        line += top && bottom ? QChar(0x2588) : top ? QChar(0x2580) : bottom ? QChar(0x2584) : QLatin1Char(' ');
      }
    }
    while (line.endsWith(QLatin1Char(' '))) line.chop(1);
    lines << line;
  }
  while (!lines.isEmpty() && lines.first().isEmpty()) lines.removeFirst();
  while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
  if (lines.isEmpty()) {
    error = QStringLiteral("No logo pixels found in: ") + files[0];
    return false;
  }
  const QString path = nativePath(files[1]);
  QDir().mkpath(QFileInfo(path).path());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write((lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8()) < 0) {
    error = QStringLiteral("Cannot write ") + files[1];
    return false;
  }
  out = QStringLiteral("Wrote ASCII art to ") + files[1];
  return true;
}

} // namespace winakase::qs::screensaver
