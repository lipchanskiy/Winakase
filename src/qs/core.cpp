#include "core.h"

#include <windows.h>

#include "apps.h"
#include "commands.h"
#include "plugins.h"
#include "log.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>

namespace winakase::qs {
namespace {
QuickshellGlobal* gInstance = nullptr;
}

ShellScreen::ShellScreen(QScreen* screen, QObject* parent): QObject(parent), mScreen(screen) {
  connect(screen, &QScreen::geometryChanged, this, &ShellScreen::geometryChanged);
  connect(screen, &QScreen::geometryChanged, this, [this](const QRect& r) {
    qInfo("screens: %s now %dx%d at %.2fx", qPrintable(name()), r.width(), r.height(), mScreen ? mScreen->devicePixelRatio() : 1.0);
  });
  connect(screen, &QScreen::physicalDotsPerInchChanged, this, &ShellScreen::geometryChanged);
}

QString ShellScreen::name() const {
  if (!mScreen) return {};
  // Windows reports "\\.\DISPLAY1"; keep the short form, it's what scripts will see.
  QString n = mScreen->name();
  if (n.startsWith(QLatin1String("\\\\.\\"))) n = n.mid(4);
  return n;
}

QuickshellGlobal::QuickshellGlobal(const QString& shellDir, const QString& home, QObject* parent)
    : QObject(parent), mShellDir(shellDir), mHome(home) {
  gInstance = this;
  rebuildScreens();
  connect(qGuiApp, &QGuiApplication::screenAdded, this, [this] { rebuildScreens(); });
  // A screen going away may still be in screens() while this is emitted (a remote
  // session swaps the monitor for its own): leave it out, or its bar stays, moved by Qt
  // onto the new screen next to that screen's own bar.
  connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen* gone) { rebuildScreens(gone); });
  connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &QuickshellGlobal::clipboardTextChanged);
}

QuickshellGlobal* QuickshellGlobal::instance() { return gInstance; }

void QuickshellGlobal::rebuildScreens(QScreen* gone) {
  QList<ShellScreen*> next;
  for (auto* screen : QGuiApplication::screens()) {
    if (screen == gone) continue;
    ShellScreen* existing = screenFor(screen);
    next << (existing ? existing : new ShellScreen(screen, this));
  }
  for (auto* old : std::as_const(mScreens)) {
    if (!next.contains(old)) old->deleteLater();
  }
  if (next == mScreens) return;
  qInfo("screens: %s", qPrintable([&] {
    QStringList names;
    for (auto* s : next) names << QStringLiteral("%1 %2x%3").arg(s->name()).arg(s->width()).arg(s->height());
    return names.join(QStringLiteral(", "));
  }()));
  mScreens = next;
  emit screensChanged();
}

ShellScreen* QuickshellGlobal::screenFor(QScreen* screen) const {
  for (auto* s : mScreens) {
    if (s->screen() == screen) return s;
  }
  return nullptr;
}

QList<QObject*> QuickshellGlobal::screens() const {
  QList<QObject*> list;
  for (auto* s : mScreens) list << s;
  return list;
}

qint32 QuickshellGlobal::processId() const { return qint32(QCoreApplication::applicationPid()); }

QString QuickshellGlobal::clipboardText() const { return QGuiApplication::clipboard()->text(); }

void QuickshellGlobal::setClipboardText(const QString& text) { QGuiApplication::clipboard()->setText(text); }

QVariant QuickshellGlobal::env(const QString& name) const {
  // Quickshell answers an unset variable with null (assigns to a string as ""), not undefined.
  if (!qEnvironmentVariableIsSet(name.toUtf8().constData())) return QVariant::fromValue(nullptr);
  return qEnvironmentVariable(name.toUtf8().constData());
}

void QuickshellGlobal::execDetached(const QVariant& context) {
  QStringList command;
  if (context.canConvert<QStringList>() && context.typeId() != QMetaType::QVariantMap) {
    command = context.toStringList();
  } else {
    command = context.toMap().value(QStringLiteral("command")).toStringList();
  }
  const auto verdict = plugins::judge(this, command);
  if (verdict == plugins::Verdict::Stopped) {
    qInfo("a plugin's command was not run: %s", qPrintable(command.join(QLatin1Char(' ')).left(200)));
    return;
  }
  launchDetached(command, verdict == plugins::Verdict::Any);
}

QString QuickshellGlobal::iconPath(const QString& icon, const QVariant& fallbackOrCheck) const {
  // Windows has no icon theme: a picture is itself, and an app's name its own icon.
  // Quickshell returns "" when `check` is true.
  if (icon.startsWith(QLatin1String("image://")) || icon.startsWith(QLatin1String("file:"))) return icon;
  if (icon.startsWith(QLatin1Char('/'))) return QStringLiteral("file://") + icon;
  if (auto* apps = DesktopEntries::instance())
    if (auto* entry = qobject_cast<DesktopEntry*>(apps->heuristicLookup(icon))) return entry->icon;
  if (fallbackOrCheck.typeId() == QMetaType::QString) return fallbackOrCheck.toString();
  return {};
}

void QuickshellGlobal::reload(bool hard) {
  Q_UNUSED(hard);
  qWarning("Quickshell.reload() is not supported yet");
}

// --- Region ---

QQmlListProperty<Region> Region::regions() {
  return QQmlListProperty<Region>(
      this, &mRegions,
      [](QQmlListProperty<Region>* list, Region* r) {
        auto* self = static_cast<Region*>(list->object);
        static_cast<QList<Region*>*>(list->data)->append(r);
        connect(r, &Region::changed, self, &Region::changed);
        emit self->changed();
      },
      [](QQmlListProperty<Region>* list) { return static_cast<QList<Region*>*>(list->data)->size(); },
      [](QQmlListProperty<Region>* list, qsizetype i) { return static_cast<QList<Region*>*>(list->data)->at(i); },
      [](QQmlListProperty<Region>* list) { static_cast<QList<Region*>*>(list->data)->clear(); });
}

bool Region::isEmpty() const {
  if (mItem || mWidth > 0 || mHeight > 0) return false;
  for (auto* r : mRegions) {
    if (!r->isEmpty()) return false;
  }
  return true;
}

QRegion Region::toRegion(QQuickItem* contentItem) const {
  QRegion region;
  if (mItem) {
    const QRectF r = mItem->mapRectToItem(contentItem, QRectF(0, 0, mItem->width(), mItem->height()));
    region = QRegion(r.toAlignedRect());
  } else if (mWidth > 0 || mHeight > 0) {
    region = QRegion(mX, mY, mWidth, mHeight, mShape == RegionShape::Ellipse ? QRegion::Ellipse : QRegion::Rectangle);
  }
  for (auto* child : mRegions) {
    const QRegion c = child->toRegion(contentItem);
    switch (child->mIntersection) {
    case Intersection::Subtract: region -= c; break;
    case Intersection::Intersect: region &= c; break;
    case Intersection::Xor: region ^= c; break;
    default: region += c; break;
    }
  }
  return region;
}

} // namespace winakase::qs
