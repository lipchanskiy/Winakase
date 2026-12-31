#include "screensaver.h"

#include "commands.h"
#include "fonts.h"
#include "io.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QProcess>
#include <QRandomGenerator>
#include <QRasterWindow>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>
#include <QtMath>

#include <cstdio>
#include <memory>
#include <vector>

#include <windows.h>
#include <appmodel.h>

namespace winakase::qs::screensaver {
namespace {

QString gHome, gData;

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
    const int width = qBound(canvas.width() < 500 ? 1 : 4, // the small picture in Windows' settings
                             qMin(int(canvas.width() * 0.62 / columns), int(canvas.height() * 0.6 / rows / 2)), 26);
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

// One effect after another, never the same twice running.
class Show {
public:
  Show(const QString& text, const Palette& palette) : mText(text), mPalette(palette) {}
  void advance(QSize size) {
    if (mScene && !mScene->over(mClock.elapsed() / 1000.0)) return;
    int effect = QRandomGenerator::global()->bounded(int(EffectCount));
    if (effect == mLast) effect = (effect + 1) % EffectCount;
    mLast = effect;
    mScene = std::make_unique<Scene>(mText, size, mPalette, Effect(effect), QRandomGenerator::global()->generate());
    mClock.restart();
  }
  void paint(QPainter& p, QSize size) {
    if (mScene) mScene->paint(p, mClock.elapsed() / 1000.0);
    else p.fillRect(QRect(QPoint(), size), mPalette.back);
  }

private:
  QString mText;
  Palette mPalette;
  std::unique_ptr<Scene> mScene;
  QElapsedTimer mClock;
  int mLast = -1;
};

class Window : public QRasterWindow {
public:
  Window(QScreen* screen, const QString& text, const Palette& palette) : mShow(text, palette) {
    setTitle(QStringLiteral("winakase-screensaver"));
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setCursor(Qt::BlankCursor);
    setScreen(screen);
    setGeometry(screen->geometry());
  }
  void advance() {
    if (mRest) return;
    mShow.advance(size());
    update();
  }
  void rest() { // black, for a screen nobody has looked at in a long while
    mRest = true;
    update();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    if (mRest) p.fillRect(QRect(QPoint(), size()), Qt::black);
    else mShow.paint(p, size());
  }

private:
  Show mShow;
  bool mRest = false;
};

struct Running {
  std::vector<std::unique_ptr<Window>> windows;
  QTimer frames;
  QElapsedTimer since;
  DWORD input = 0;
};

DWORD lastInput() {
  LASTINPUTINFO info{sizeof(info), 0};
  GetLastInputInfo(&info);
  return info.dwTime;
}

QString scr() { return QDir::toNativeSeparators(gData + QStringLiteral("/Winakase.scr")); }

// Windows' choice of a screensaver has no function to ask, only this value.
bool chosen() {
  wchar_t path[MAX_PATH] = {}, whole[MAX_PATH] = {};
  DWORD size = sizeof(path);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"SCRNSAVE.EXE", RRF_RT_REG_SZ, nullptr, path, &size) != ERROR_SUCCESS) return false;
  if (!GetLongPathNameW(path, whole, MAX_PATH)) return false; // Windows may keep the short names
  return QString::fromWCharArray(whole).compare(scr(), Qt::CaseInsensitive) == 0;
}

bool offscreen() { return QGuiApplication::platformName() == QLatin1String("offscreen"); }

void write(const QString& path, const QByteArray& bytes) {
  if (read(path) == bytes) return;
  // While Windows shows it the file is taken: the next start has another go.
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qWarning("screensaver: cannot write %s", qPrintable(path));
}

} // namespace

bool on() {
  BOOL active = FALSE;
  return chosen() && SystemParametersInfoW(SPI_GETSCREENSAVEACTIVE, 0, &active, 0) && active;
}

void start() {
  qInfo("screensaver: started from Winakase");
  if (offscreen()) return;
  qint64 pid = 0;
  if (QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--screensaver"), QString::number(GetCurrentProcessId())}, {}, &pid)) AllowSetForegroundWindow(DWORD(pid));
}

void settings() {
  // Not chosen yet: the same as Install in the file's own menu, which chooses it and opens the settings.
  const bool install = !chosen();
  const QString own = install ? QStringLiteral("desk.cpl,InstallScreenSaver ") + scr() : QStringLiteral("desk.cpl,,@screensaver");
  qInfo("screensaver: Windows' settings (%s)", qPrintable(own));
  if (offscreen()) return;
  QProcess rundll;
  rundll.setProgram(install ? QStringLiteral("rundll32.exe") : QStringLiteral("control.exe"));
  rundll.setNativeArguments(own); // unquoted, as the library wants it
  rundll.startDetached();
}

bool toggle() {
  const bool now = !on();
  if (now && !chosen()) {
    settings();
    return false;
  }
  if (!offscreen()) SystemParametersInfoW(SPI_SETSCREENSAVEACTIVE, now, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
  return true;
}

void prepare(const QString& home, const QString& omarchy, const QString& data) {
  gHome = home;
  gData = data;
  // Omarchy's installer puts them there, for the menu's Appearance > Branding.
  QDir().mkpath(home + QStringLiteral("/.config/omarchy/branding"));
  if (!QFileInfo::exists(brandingFile("screensaver.txt"))) QFile::copy(omarchy + QStringLiteral("/logo.txt"), brandingFile("screensaver.txt"));
  if (!QFileInfo::exists(brandingFile("about.txt"))) QFile::copy(omarchy + QStringLiteral("/icon.txt"), brandingFile("about.txt"));

  // What Windows starts, and where that finds Winakase (src/scr/main.cpp).
  const QByteArray program = read(QCoreApplication::applicationDirPath() + QStringLiteral("/winakase-screensaver.exe"));
  if (program.isEmpty()) return qWarning("screensaver: winakase-screensaver.exe is missing");
  wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1] = {};
  UINT32 length = PACKAGE_FAMILY_NAME_MAX_LENGTH + 1;
  const QString where = GetCurrentPackageFamilyName(&length, family) == ERROR_SUCCESS ? QString::fromWCharArray(family) : QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
  write(scr(), program);
  write(data + QStringLiteral("/screensaver.txt"), (where + QLatin1Char('\n') + QDir::toNativeSeparators(home) + QLatin1Char('\n')).toUtf8());
}

namespace {

// The small picture, in a window of another process: a plain one, as Qt doesn't survive it
// when that window goes and takes its own along.
QImage gSmall;

LRESULT CALLBACK smallProc(HWND window, UINT message, WPARAM w, LPARAM l) {
  if (message == WM_ERASEBKGND) return 1;
  if (message != WM_PAINT && message != WM_PRINTCLIENT) return DefWindowProcW(window, message, w, l);
  PAINTSTRUCT paint{};
  const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint) : HDC(w);
  BITMAPINFO info{};
  info.bmiHeader = {sizeof(BITMAPINFOHEADER), gSmall.width(), -gSmall.height(), 1, 32, BI_RGB, 0, 0, 0, 0, 0};
  SetDIBitsToDevice(dc, 0, 0, gSmall.width(), gSmall.height(), 0, 0, 0, gSmall.height(), gSmall.constBits(), &info, DIB_RGB_COLORS);
  if (message == WM_PAINT) EndPaint(window, &paint);
  return 0;
}

int showSmall(HWND frame, HANDLE starter, const QString& text, const Palette& palette) {
  // In that window's scale: a child of another one is put in the wrong place.
  SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(frame));
  RECT area{};
  if (!GetClientRect(frame, &area) || area.right < 1 || area.bottom < 1) return 1;
  gSmall = QImage(area.right, area.bottom, QImage::Format_RGB32);
  gSmall.fill(palette.back);
  WNDCLASSW kind{};
  kind.lpfnWndProc = smallProc;
  kind.lpszClassName = L"WinakaseScreensaver";
  kind.hInstance = GetModuleHandleW(nullptr);
  RegisterClassW(&kind);
  const HWND window = CreateWindowExW(0, kind.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 0, 0, area.right, area.bottom, frame, nullptr, kind.hInstance, nullptr);
  if (!window) return 1;
  Show show(text, palette);
  QTimer frames;
  QObject::connect(&frames, &QTimer::timeout, qApp, [&] {
    if (WaitForSingleObject(starter, 0) == WAIT_OBJECT_0 || !IsWindow(window)) return QCoreApplication::quit();
    show.advance(gSmall.size());
    {
      QPainter p(&gSmall);
      show.paint(p, gSmall.size());
    }
    InvalidateRect(window, nullptr, FALSE);
  });
  frames.start(33);
  return QCoreApplication::exec();
}

} // namespace

int show(const QString& home, const QString& omarchy, quint32 parent, quintptr frame) {
  gHome = home;
  // Not one over the other: Windows' and the menu's, or two of Windows'.
  if (!frame) {
    CreateMutexW(nullptr, TRUE, L"Local\\Winakase.Screensaver");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
  }
  const HANDLE starter = OpenProcess(SYNCHRONIZE, FALSE, parent);
  if (!starter) return 1;
  QString text = QString::fromUtf8(read(brandingFile("screensaver.txt")));
  if (text.trimmed().isEmpty()) text = QString::fromUtf8(read(omarchy + QStringLiteral("/logo.txt")));
  if (text.trimmed().isEmpty()) return 1;
  const Palette palette = themePalette();
  if (frame) return showSmall(HWND(frame), starter, text, palette);
  const HWND before = GetForegroundWindow();
  Running run;
  run.input = lastInput();
  run.since.start();
  for (QScreen* screen : QGuiApplication::screens()) {
    run.windows.push_back(std::make_unique<Window>(screen, text, palette));
    run.windows.back()->show();
  }
  // The keys that end it aren't typed into the window under it.
  run.windows.front()->requestActivate();
  QObject::connect(&run.frames, &QTimer::timeout, qApp, [&] {
    const DWORD input = lastInput();
    // The key or click that started it is still on its way up.
    if (run.since.elapsed() < 700) run.input = input;
    if (input != run.input || WaitForSingleObject(starter, 0) == WAIT_OBJECT_0) return QCoreApplication::quit();
    if (run.since.elapsed() > 30 * 60 * 1000 && run.frames.interval() != 500) {
      run.frames.setInterval(500);
      for (const auto& window : run.windows) window->rest();
    }
    for (const auto& window : run.windows) window->advance();
  });
  run.frames.start(33);
  std::printf("screensaver: %d windows\n", int(run.windows.size()));
  std::fflush(__acrt_iob_func(1));
  const int code = QCoreApplication::exec();
  if (before && GetForegroundWindow() == HWND(run.windows.front()->winId())) SetForegroundWindow(before);
  return code;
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
