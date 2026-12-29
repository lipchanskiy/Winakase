#include "windows.h"

#include "appbar.h"
#include "core.h"
#include "wm/wm.h"

#include <QGuiApplication>
#include <QQuickGraphicsDevice>
#include <QScreen>
#include <QCursor>
#include <QSet>
#include <QTimer>

#include <d3d11.h>
#include <iterator>

namespace winakase::qs {

// --- WlrLayershell ---

void HyprlandWindow::setOpacity(qreal v) {
  if (qFuzzyCompare(v + 1, mOpacity + 1)) return;
  mOpacity = v;
  if (auto* window = qobject_cast<ProxyWindowBase*>(parent())) window->backingWindow()->setOpacity(v);
  emit changed();
}

WlrLayershell* WlrLayershell::qmlAttachedProperties(QObject* object) { return new WlrLayershell(object); }

void WlrLayershell::setLayer(int v) {
  if (v == mLayer) return;
  mLayer = v;
  emit changed();
}

void WlrLayershell::setNs(const QString& v) {
  if (v == mNamespace) return;
  mNamespace = v;
  emit changed();
}

void WlrLayershell::setKeyboardFocus(int v) {
  if (v == mKeyboardFocus) return;
  mKeyboardFocus = v;
  emit changed();
}

// --- TransformWatcher ---

void TransformWatcher::setA(QQuickItem* item) {
  if (item == mA) return;
  mA = item;
  emit aChanged();
  rewatch();
}

void TransformWatcher::setB(QQuickItem* item) {
  if (item == mB) return;
  mB = item;
  emit bChanged();
  rewatch();
}

void TransformWatcher::setCommonParent(QQuickItem* item) {
  if (item == mCommon) return;
  mCommon = item;
  emit commonParentChanged();
  rewatch();
}

void TransformWatcher::bump() {
  mGeneration++;
  emit transformChanged();
}

void TransformWatcher::rewatch() {
  for (const auto& c : std::as_const(mConnections)) disconnect(c);
  mConnections.clear();
  // Both chains up to the common parent (or the root): a's position counts as much as b's.
  QSet<QQuickItem*> seen;
  for (QQuickItem* start : {mB.data(), mA.data()}) {
    for (QQuickItem* item = start; item && !seen.contains(item); item = item->parentItem()) {
      seen.insert(item);
      for (auto signal : {&QQuickItem::xChanged, &QQuickItem::yChanged, &QQuickItem::widthChanged, &QQuickItem::heightChanged})
        mConnections << connect(item, signal, this, &TransformWatcher::bump);
      // A new parent is a new chain.
      mConnections << connect(item, &QQuickItem::parentChanged, this, [this] { QMetaObject::invokeMethod(this, &TransformWatcher::rewatch, Qt::QueuedConnection); });
      mConnections << connect(item, &QObject::destroyed, this, [this] { QMetaObject::invokeMethod(this, &TransformWatcher::rewatch, Qt::QueuedConnection); });
      if (item == mCommon) break;
    }
  }
  bump();
}

// --- QsWindowAttached ---

namespace {
const char* kProxyProperty = "_winakaseProxyWindow";

ProxyWindowBase* proxyFor(QQuickWindow* window) {
  return window ? window->property(kProxyProperty).value<ProxyWindowBase*>() : nullptr;
}
} // namespace

QsWindowAttached::QsWindowAttached(QQuickItem* item): QObject(item), mItem(item) {
  connect(item, &QQuickItem::windowChanged, this, &QsWindowAttached::windowChanged);
}

QsWindowAttached* QsWindowAttached::qmlAttachedProperties(QObject* object) {
  auto* item = qobject_cast<QQuickItem*>(object);
  return item ? new QsWindowAttached(item) : nullptr;
}

QObject* QsWindowAttached::window() const { return mItem ? proxyFor(mItem->window()) : nullptr; }

QQuickItem* QsWindowAttached::contentItem() const {
  return mItem && mItem->window() ? mItem->window()->contentItem() : nullptr;
}

QPointF QsWindowAttached::itemPosition(QQuickItem* item) const {
  return item ? item->mapToScene(QPointF(0, 0)) : QPointF();
}

QRectF QsWindowAttached::itemRect(QQuickItem* item) const {
  return item ? item->mapRectToScene(QRectF(0, 0, item->width(), item->height())) : QRectF();
}

// --- ProxyWindowBase ---

namespace {
QSet<ProxyWindowBase*>& maskedWindows();

// One Direct3D 11 device for every window. Qt gives each window a device of its own, and
// the GPU driver runs its own threads for each (17 with Intel's) and keeps memory for it:
// the bar, the wallpaper and every panel once opened, 100 MB and more apiece. All
// windows render on the GUI thread (the basic render loop, set in main), so they can
// share the one immediate context. WINAKASE_SHARED_DEVICE=0 goes back to Qt's way.
QQuickGraphicsDevice sharedGraphicsDevice() {
  static ID3D11Device* device = nullptr;
  static ID3D11DeviceContext* context = nullptr;
  static const bool tried = [] {
    if (qEnvironmentVariable("WINAKASE_SHARED_DEVICE") == QLatin1String("0")) return true;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, &context);
    if (FAILED(hr)) {
      qWarning("graphics: no shared Direct3D 11 device (0x%08lx), a device per window", hr);
      device = nullptr;
      context = nullptr;
    } else {
      qInfo("graphics: one Direct3D 11 device for all windows");
    }
    return true;
  }();
  Q_UNUSED(tried);
  return device ? QQuickGraphicsDevice::fromDeviceAndContext(device, context) : QQuickGraphicsDevice();
}
}

ProxyWindowBase::ProxyWindowBase(QObject* parent)
    : QObject(parent), mWindow(new QQuickWindow()), mSurfaceFormat(new SurfaceFormat(this)) {
  if (const QQuickGraphicsDevice device = sharedGraphicsDevice(); !device.isNull()) mWindow->setGraphicsDevice(device);
  mWindow->setProperty(kProxyProperty, QVariant::fromValue(this));
  mWindow->setColor(mColor);
  connect(mWindow, &QWindow::widthChanged, this, &ProxyWindowBase::widthChanged);
  connect(mWindow, &QWindow::heightChanged, this, &ProxyWindowBase::heightChanged);
  connect(mWindow, &QWindow::visibleChanged, this, &ProxyWindowBase::visibleChanged);
  connect(mWindow, &QWindow::screenChanged, this, &ProxyWindowBase::devicePixelRatioChanged);
  connect(mWindow, &QWindow::screenChanged, this, [this] {
    if (!mScreen) emit screenChanged();
  });
  connect(mSurfaceFormat, &SurfaceFormat::changed, this, &ProxyWindowBase::scheduleUpdate);
  // An Exclusive layer surface keeps the keyboard for as long as it is mapped: on Wayland
  // no other window can take it, so a menu stays modal. Windows lets a click, Alt+Tab or
  // an app's own activation move it; take it back.
  connect(mWindow, &QWindow::activeChanged, this, [this] {
    if (mWindow->isActive() || !mVisible || !mWindow->isVisible() || !holdsKeyboard()) return;
    QTimer::singleShot(0, this, [this] {
      if (mWindow->isActive() || !mVisible || !mWindow->isVisible() || !holdsKeyboard()) return;
      wm::takeForeground(reinterpret_cast<HWND>(mWindow->winId()));
      mWindow->requestActivate();
    });
  });
}

ProxyWindowBase::~ProxyWindowBase() {
  maskedWindows().remove(this);
  if (!mLoggedPlace.isEmpty()) qInfo("window: %s gone (0x%llx)", qPrintable(mWindow->title()), static_cast<unsigned long long>(mWindow->winId()));
  // Items in `data` belong to the content item; let the window take them down.
  delete mWindow;
}

void ProxyWindowBase::componentComplete() {
  mComplete = true;
  applyNow();
  emit windowConnected();
}

void ProxyWindowBase::scheduleUpdate() {
  if (!mComplete || mUpdateQueued) return;
  mUpdateQueued = true;
  // Coalesce: bindings often change anchors, size and visibility in one go.
  QTimer::singleShot(0, this, [this] {
    mUpdateQueued = false;
    applyNow();
  });
}

void ProxyWindowBase::applyNow() {
  Qt::WindowFlags flags = windowFlags();
  if (mClickThrough) flags |= Qt::WindowTransparentForInput;
  if (mWindow->flags() != flags) {
    const bool wasVisible = mWindow->isVisible();
    mWindow->setFlags(flags);
    if (wasVisible) mWindow->setVisible(true);
  }
  if (QScreen* target = targetScreen(); target && mWindow->screen() != target) mWindow->setScreen(target);
  // The same display can change size and scale in place (RDP connecting to a session
  // that was on the local screen): the window follows it, not only a change of screen.
  if (QScreen* target = targetScreen(); target != mWatchedScreen) {
    if (mWatchedScreen) disconnect(mWatchedScreen, nullptr, this, nullptr);
    mWatchedScreen = target;
    if (target) {
      connect(target, &QScreen::geometryChanged, this, &ProxyWindowBase::scheduleUpdate);
      connect(target, &QScreen::availableGeometryChanged, this, &ProxyWindowBase::scheduleUpdate);
      connect(target, &QScreen::logicalDotsPerInchChanged, this, &ProxyWindowBase::scheduleUpdate);
    }
  }
  updateGeometry();
  // Which screen each shell window is on, as it changes: screens coming and going
  // (RDP and the console) have left a window behind before.
  if (mVisible && !mWindow->title().isEmpty()) {
    const auto* shellScreen = qobject_cast<ShellScreen*>(mScreen.data());
    const QString place = mWindow->title() + QLatin1Char(' ') +
                          (shellScreen ? shellScreen->name() : wm::screenName(mWindow->screen())) + QLatin1Char(' ') +
                          QStringLiteral("%1x%2").arg(mWindow->width()).arg(mWindow->height());
    if (place != mLoggedPlace) {
      mLoggedPlace = place;
      qInfo("window: %s (0x%llx)", qPrintable(place), static_cast<unsigned long long>(mWindow->winId()));
    }
  }
  applyMask();
  if (mWindow->isVisible() != mVisible) {
    mWindow->setVisible(mVisible);
    // A Wayland compositor gives an Exclusive or OnDemand layer surface the keyboard as it
    // maps. Windows would leave it with whatever window had it: the menu would open while
    // typing still went to the window underneath.
    if (mVisible && takesKeyboard()) {
      wm::takeForeground(reinterpret_cast<HWND>(mWindow->winId()));
      mWindow->requestActivate();
    }
  }
  if (belowWindows()) AppBar::sinkToDesktop(mVisible ? quintptr(mWindow->winId()) : 0, isBackgroundLayer());
}

// Quickshell masks input only (Wayland input regions). Win32 can make a window
// click-through only as a whole, so masked windows flip WS_EX_TRANSPARENT as the
// cursor enters or leaves their mask region.
// TODO: drive this from a WH_MOUSE_LL hook in winakase-wm instead of a timer.
namespace {
QSet<ProxyWindowBase*>& maskedWindows() {
  static QSet<ProxyWindowBase*> set;
  return set;
}

QTimer* hitTestTimer() {
  static QTimer* timer = [] {
    auto* t = new QTimer(qGuiApp);
    t->setInterval(50);
    QObject::connect(t, &QTimer::timeout, [] {
      for (auto* w : std::as_const(maskedWindows())) w->updateHitTest();
    });
    return t;
  }();
  return timer;
}
} // namespace

void ProxyWindowBase::applyMask() {
  if (mMask) {
    maskedWindows().insert(this);
    hitTestTimer()->start();
  } else {
    maskedWindows().remove(this);
  }
  updateHitTest();
}

void ProxyWindowBase::updateHitTest() {
  bool clickThrough = clickThroughAlways();
  if (!clickThrough && mMask) {
    const QRegion region = mMask->toRegion(contentItem());
    clickThrough = region.isEmpty() || !region.contains(mWindow->mapFromGlobal(QCursor::pos()));
  }
  if (mClickThrough == clickThrough) return;
  mClickThrough = clickThrough;
  mWindow->setFlag(Qt::WindowTransparentForInput, clickThrough);
}

void ProxyWindowBase::setVisible(bool visible) {
  if (visible == mVisible) return;
  mVisible = visible;
  if (visible && !mScreen) {
    mOutput = nullptr;
    // Before anything in it asks which screen it is on.
    if (QScreen* target = targetScreen(); mComplete && target && !mWindow->isVisible() && mWindow->screen() != target) mWindow->setScreen(target);
  }
  emit visibleChanged();
  scheduleUpdate();
}

void ProxyWindowBase::setImplicitWidth(qint32 v) {
  if (v == mImplicitWidth) return;
  mImplicitWidth = v;
  emit implicitWidthChanged();
  scheduleUpdate();
}

void ProxyWindowBase::setImplicitHeight(qint32 v) {
  if (v == mImplicitHeight) return;
  mImplicitHeight = v;
  emit implicitHeightChanged();
  scheduleUpdate();
}

QObject* ProxyWindowBase::screen() const {
  if (mScreen) return mScreen;
  auto* global = QuickshellGlobal::instance();
  return global ? global->screenFor(mWindow->screen()) : nullptr;
}

void ProxyWindowBase::setScreen(QObject* screen) {
  if (screen == mScreen) return;
  mScreen = screen;
  emit screenChanged();
  scheduleUpdate();
}

QScreen* ProxyWindowBase::targetScreen() const {
  if (auto* shellScreen = qobject_cast<ShellScreen*>(mScreen.data()); shellScreen && shellScreen->screen()) {
    return shellScreen->screen();
  }
  // One that names no screen (the menu, the launcher, the clipboard) opens on the monitor in
  // use and stays there for as long as it is shown.
  if (!mOutput) {
    auto* wm = wm::WindowManager::instance();
    mOutput = wm ? wm->focusedScreen() : nullptr;
  }
  return mOutput ? mOutput.data() : QGuiApplication::primaryScreen();
}

void ProxyWindowBase::setColor(const QColor& color) {
  if (color == mColor) return;
  mColor = color;
  mWindow->setColor(color);
  emit colorChanged();
}

void ProxyWindowBase::setMask(Region* mask) {
  if (mask == mMask) return;
  if (mMask) disconnect(mMask, nullptr, this, nullptr);
  mMask = mask;
  if (mMask) connect(mMask, &Region::changed, this, &ProxyWindowBase::scheduleUpdate);
  emit maskChanged();
  scheduleUpdate();
}

QQmlListProperty<QObject> ProxyWindowBase::data() {
  return QQmlListProperty<QObject>(
      this, &mData,
      [](QQmlListProperty<QObject>* list, QObject* obj) {
        auto* self = static_cast<ProxyWindowBase*>(list->object);
        static_cast<QList<QObject*>*>(list->data)->append(obj);
        if (auto* item = qobject_cast<QQuickItem*>(obj)) {
          item->setParentItem(self->contentItem());
        } else if (auto* window = qobject_cast<ProxyWindowBase*>(obj)) {
          window->setParent(self);
        } else if (!obj->parent()) {
          obj->setParent(self);
        }
      },
      [](QQmlListProperty<QObject>* list) { return static_cast<QList<QObject*>*>(list->data)->size(); },
      [](QQmlListProperty<QObject>* list, qsizetype i) { return static_cast<QList<QObject*>*>(list->data)->at(i); },
      [](QQmlListProperty<QObject>* list) { static_cast<QList<QObject*>*>(list->data)->clear(); });
}

// --- PanelWindow ---

PanelWindow::PanelWindow(QObject* parent)
    : ProxyWindowBase(parent), mAnchors(new EdgeGroup(this)), mMargins(new MarginGroup(this)) {
  connect(mAnchors, &EdgeGroup::changed, this, &PanelWindow::scheduleUpdate);
  connect(mMargins, &MarginGroup::changed, this, &PanelWindow::scheduleUpdate);
  connect(mWindow, &QWindow::screenChanged, this, &PanelWindow::scheduleUpdate);
}

PanelWindow::~PanelWindow() = default;

void PanelWindow::setExclusiveZone(qint32 v) {
  if (v == mExclusiveZone) return;
  mExclusiveZone = v;
  emit exclusiveZoneChanged();
  scheduleUpdate();
}

void PanelWindow::setExclusionMode(int v) {
  if (v == mExclusionMode) return;
  mExclusionMode = v;
  emit exclusionModeChanged();
  scheduleUpdate();
}

bool PanelWindow::clickThroughAlways() const {
  const auto* shell = layershell();
  return shell && shell->layer() == WlrLayer::Background;
}

WlrLayershell* PanelWindow::layershell() const {
  auto* attached = qmlAttachedPropertiesObject<WlrLayershell>(const_cast<PanelWindow*>(this), false);
  auto* shell = qobject_cast<WlrLayershell*>(attached);
  if (shell && !shell->property("_winakaseConnected").toBool()) {
    shell->setProperty("_winakaseConnected", true);
    connect(shell, &WlrLayershell::changed, this, &PanelWindow::scheduleUpdate);
  }
  return shell;
}

bool PanelWindow::isBackgroundLayer() const {
  const auto* shell = layershell();
  return shell && shell->layer() == WlrLayer::Background;
}

bool PanelWindow::holdsKeyboard() const {
  const auto* shell = layershell();
  return shell && shell->keyboardFocus() == WlrKeyboardFocus::Exclusive;
}

bool PanelWindow::takesKeyboard() const {
  const auto* shell = layershell();
  return shell && shell->keyboardFocus() != WlrKeyboardFocus::None;
}

bool PanelWindow::belowWindows() const {
  const auto* shell = layershell();
  return !((shell ? shell->layer() : WlrLayer::Top) >= WlrLayer::Top && mAboveWindows);
}

Qt::WindowFlags PanelWindow::windowFlags() const {
  // Tool: no taskbar button / Alt+Tab entry, like a layer surface.
  Qt::WindowFlags flags = Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint;
  const auto* shell = layershell();
  const int layer = shell ? shell->layer() : WlrLayer::Top;
  // Below windows: no WindowStaysOnBottomHint. Qt would pin the window to HWND_BOTTOM,
  // which is under Explorer's desktop, so the desktop would cover the wallpaper.
  // AppBar::sinkToDesktop() stacks it right above the desktop instead.
  if (layer >= WlrLayer::Top && mAboveWindows) flags |= Qt::WindowStaysOnTopHint;
  const int focus = shell ? shell->keyboardFocus() : WlrKeyboardFocus::None;
  if (focus == WlrKeyboardFocus::None && !mFocusable) flags |= Qt::WindowDoesNotAcceptFocus;
  return flags;
}

void PanelWindow::updateGeometry() {
  // The layer namespace doubles as the window title: handy in window tools and logs.
  // Window title from the layer namespace, under our name: "omarchy-bar" -> "winakase-bar".
  // Only a label (logs, captures, accessibility); nothing matches windows by it.
  if (const auto* shell = layershell()) {
    QString title = shell->ns();
    if (title.startsWith(QLatin1String("omarchy-"))) title = title.mid(8);
    title = QStringLiteral("winakase-") + (title.isEmpty() ? QStringLiteral("panel") : title);
    if (mWindow->title() != title) mWindow->setTitle(title);
  }
  QScreen* screen = targetScreen();
  if (!screen) return;
  const QRect area = screen->geometry();
  const auto& a = *mAnchors;
  const auto& m = *mMargins;

  const int w = (a.left && a.right) ? area.width() - m.left - m.right : qMax(1, implicitWidth());
  const int h = (a.top && a.bottom) ? area.height() - m.top - m.bottom : qMax(1, implicitHeight());
  int x = area.x() + (area.width() - w) / 2;
  int y = area.y() + (area.height() - h) / 2;
  if (a.left) x = area.x() + m.left;
  else if (a.right) x = area.x() + area.width() - w - m.right;
  if (a.top) y = area.y() + m.top;
  else if (a.bottom) y = area.y() + area.height() - h - m.bottom;

  const QRect geometry(x, y, w, h);
  if (mWindow->geometry() != geometry) mWindow->setGeometry(geometry);
  updateAppBar(geometry);
}

void PanelWindow::updateAppBar(const QRect& geometry) {
  const auto& a = *mAnchors;
  // An exclusive zone needs exactly one edge the surface hugs along its length.
  AppBar::Edge edge = AppBar::Edge::Top;
  int edgeCount = 0;
  if (a.top && a.left && a.right && !a.bottom) edge = AppBar::Edge::Top, edgeCount = 1;
  else if (a.bottom && a.left && a.right && !a.top) edge = AppBar::Edge::Bottom, edgeCount = 1;
  else if (a.left && a.top && a.bottom && !a.right) edge = AppBar::Edge::Left, edgeCount = 1;
  else if (a.right && a.top && a.bottom && !a.left) edge = AppBar::Edge::Right, edgeCount = 1;

  const int zone = mExclusionMode == ExclusionMode::Ignore ? 0
                   : mExclusionMode == ExclusionMode::Auto
                       ? ((edge == AppBar::Edge::Left || edge == AppBar::Edge::Right) ? geometry.width() : geometry.height())
                       : mExclusiveZone;

  if (edgeCount != 1 || zone <= 0 || !isVisible()) {
    if (mAppBar) qInfo("appbar: release %s (edges=%d zone=%d visible=%d)", qPrintable(mWindow->title()), edgeCount, zone, isVisible());
    if (mAppBar) mAppBar->release();
    return;
  }
  if (!mAppBar) mAppBar = std::make_unique<AppBar>(mWindow);

  QRect reserved = geometry;
  switch (edge) {
  case AppBar::Edge::Top: reserved.setHeight(zone); break;
  case AppBar::Edge::Bottom: reserved.setTop(geometry.bottom() - zone + 1); break;
  case AppBar::Edge::Left: reserved.setWidth(zone); break;
  case AppBar::Edge::Right: reserved.setLeft(geometry.right() - zone + 1); break;
  }
  mAppBar->reserve(edge, reserved, targetScreen());
}

// --- PopupWindow ---

PopupAnchor::PopupAnchor(QObject* parent): QObject(parent), mRect(new PopupRect(this)) {
  connect(mRect, &PopupRect::changed, this, &PopupAnchor::changed);
}

PopupWindow::PopupWindow(QObject* parent): ProxyWindowBase(parent), mAnchor(new PopupAnchor(this)) {
  connect(mAnchor, &PopupAnchor::changed, this, &PopupWindow::scheduleUpdate);
  setVisible(false); // Quickshell popups start hidden
}

void PopupWindow::setParentWindow(QObject* w) {
  if (w == mAnchor->window) return;
  mAnchor->window = w;
  emit parentWindowChanged();
  scheduleUpdate();
}

Qt::WindowFlags PopupWindow::windowFlags() const {
  return Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowStaysOnTopHint;
}

void PopupWindow::updateGeometry() {
  QPoint origin;
  if (auto* parent = qobject_cast<ProxyWindowBase*>(mAnchor->window.data())) {
    origin = parent->backingWindow()->position();
  }
  QPoint offset(mRelativeX, mRelativeY);
  if (mAnchor->item) {
    offset = mAnchor->item->mapToScene(QPointF(0, mAnchor->item->height())).toPoint();
  } else if (mAnchor->rect()->width || mAnchor->rect()->height || mAnchor->rect()->x || mAnchor->rect()->y) {
    offset = QPoint(mAnchor->rect()->x, mAnchor->rect()->y + mAnchor->rect()->height);
  }
  emit mAnchor->anchoring();
  mWindow->setGeometry(QRect(origin + offset, QSize(qMax(1, implicitWidth()), qMax(1, implicitHeight()))));
}

// --- FloatingWindow ---

FloatingWindow::FloatingWindow(QObject* parent): ProxyWindowBase(parent) {}

void FloatingWindow::setTitle(const QString& t) {
  if (t == mWindow->title()) return;
  mWindow->setTitle(t);
  emit titleChanged();
}

void FloatingWindow::setMinimumSize(const QSize& s) {
  mWindow->setMinimumSize(s);
  emit sizeLimitsChanged();
}

void FloatingWindow::setMaximumSize(const QSize& s) {
  mWindow->setMaximumSize(s);
  emit sizeLimitsChanged();
}

Qt::WindowFlags FloatingWindow::windowFlags() const { return Qt::Window; }

void FloatingWindow::updateGeometry() {
  if (mPlaced) return;
  mPlaced = true;
  mWindow->resize(qMax(200, implicitWidth()), qMax(150, implicitHeight()));
}

} // namespace winakase::qs
