#pragma once

// Quickshell window types (PanelWindow, PopupWindow, FloatingWindow) and the
// WlrLayershell attached object, mapped onto plain top-level Win32 windows.

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QQmlListProperty>
#include <QQmlParserStatus>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QtQml/qqml.h>

#include <memory>

namespace winakase::qs {

class Region;
class ShellScreen;
class AppBar;

class ExclusionMode : public QObject {
  Q_OBJECT
public:
  enum Enum { Normal = 0, Ignore = 1, Auto = 2 };
  Q_ENUM(Enum)
};

class WlrLayer : public QObject {
  Q_OBJECT
public:
  enum Enum { Background = 0, Bottom = 1, Top = 2, Overlay = 3 };
  Q_ENUM(Enum)
};

class WlrKeyboardFocus : public QObject {
  Q_OBJECT
public:
  enum Enum { None = 0, Exclusive = 1, OnDemand = 2 };
  Q_ENUM(Enum)
};

// `WlrLayershell.layer: ...` etc. On Windows: z-order band and focus policy.
// HyprlandWindow.opacity on a window of the shell's.
class HyprlandWindow : public QObject {
  Q_OBJECT
  Q_PROPERTY(qreal opacity READ opacity WRITE setOpacity NOTIFY changed)
  Q_PROPERTY(QObject* visibleMask MEMBER mMask NOTIFY changed)
  QML_ATTACHED(HyprlandWindow)

public:
  using QObject::QObject;
  static HyprlandWindow* qmlAttachedProperties(QObject* object) { return new HyprlandWindow(object); }
  qreal opacity() const { return mOpacity; }
  void setOpacity(qreal v);

signals:
  void changed();

private:
  qreal mOpacity = 1;
  QObject* mMask = nullptr;
};

class WlrLayershell : public QObject {
  Q_OBJECT
  Q_PROPERTY(int layer READ layer WRITE setLayer NOTIFY changed)
  Q_PROPERTY(QString namespace READ ns WRITE setNs NOTIFY changed)
  Q_PROPERTY(int keyboardFocus READ keyboardFocus WRITE setKeyboardFocus NOTIFY changed)
  Q_PROPERTY(int cursorShape READ cursorShape WRITE setCursorShape NOTIFY changed)
  QML_ATTACHED(WlrLayershell)

public:
  using QObject::QObject;
  static WlrLayershell* qmlAttachedProperties(QObject* object);

  int layer() const { return mLayer; }
  void setLayer(int v);
  QString ns() const { return mNamespace; }
  void setNs(const QString& v);
  int keyboardFocus() const { return mKeyboardFocus; }
  void setKeyboardFocus(int v);
  int cursorShape() const { return mCursorShape; }
  void setCursorShape(int v) { mCursorShape = v; }

signals:
  void changed();

private:
  int mLayer = WlrLayer::Top;
  QString mNamespace = QStringLiteral("quickshell");
  int mKeyboardFocus = WlrKeyboardFocus::None;
  int mCursorShape = 0;
};

class EdgeGroup : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool left MEMBER left NOTIFY changed)
  Q_PROPERTY(bool right MEMBER right NOTIFY changed)
  Q_PROPERTY(bool top MEMBER top NOTIFY changed)
  Q_PROPERTY(bool bottom MEMBER bottom NOTIFY changed)
public:
  using QObject::QObject;
  bool left = false, right = false, top = false, bottom = false;
signals:
  void changed();
};

class MarginGroup : public QObject {
  Q_OBJECT
  Q_PROPERTY(qint32 left MEMBER left NOTIFY changed)
  Q_PROPERTY(qint32 right MEMBER right NOTIFY changed)
  Q_PROPERTY(qint32 top MEMBER top NOTIFY changed)
  Q_PROPERTY(qint32 bottom MEMBER bottom NOTIFY changed)
public:
  using QObject::QObject;
  qint32 left = 0, right = 0, top = 0, bottom = 0;
signals:
  void changed();
};

class SurfaceFormat : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool opaque MEMBER opaque NOTIFY changed)
public:
  using QObject::QObject;
  bool opaque = true;
signals:
  void changed();
};

class ProxyWindowBase : public QObject, public QQmlParserStatus {
  Q_OBJECT
  Q_INTERFACES(QQmlParserStatus)
  Q_PROPERTY(QQuickWindow* _backingWindow READ backingWindow CONSTANT)
  Q_PROPERTY(QQuickItem* contentItem READ contentItem CONSTANT)
  Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY visibleChanged)
  Q_PROPERTY(bool backingWindowVisible READ isBackingVisible NOTIFY visibleChanged)
  Q_PROPERTY(qint32 implicitWidth READ implicitWidth WRITE setImplicitWidth NOTIFY implicitWidthChanged)
  Q_PROPERTY(qint32 implicitHeight READ implicitHeight WRITE setImplicitHeight NOTIFY implicitHeightChanged)
  Q_PROPERTY(qint32 width READ width WRITE setWidth NOTIFY widthChanged)
  Q_PROPERTY(qint32 height READ height WRITE setHeight NOTIFY heightChanged)
  Q_PROPERTY(qreal devicePixelRatio READ devicePixelRatio NOTIFY devicePixelRatioChanged)
  Q_PROPERTY(QObject* screen READ screen WRITE setScreen NOTIFY screenChanged)
  Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
  Q_PROPERTY(winakase::qs::Region* mask READ mask WRITE setMask NOTIFY maskChanged)
  Q_PROPERTY(winakase::qs::SurfaceFormat* surfaceFormat READ surfaceFormat CONSTANT)
  Q_PROPERTY(bool updatesEnabled MEMBER mUpdatesEnabled NOTIFY updatesEnabledChanged)
  Q_PROPERTY(QQmlListProperty<QObject> data READ data)
  Q_CLASSINFO("DefaultProperty", "data")

public:
  explicit ProxyWindowBase(QObject* parent = nullptr);
  ~ProxyWindowBase() override;

  void classBegin() override {}
  void componentComplete() override;

  QQuickWindow* backingWindow() const { return mWindow; }
  QQuickItem* contentItem() const { return mWindow->contentItem(); }
  bool isVisible() const { return mVisible; }
  void setVisible(bool visible);
  bool isBackingVisible() const { return mWindow->isVisible(); }
  qint32 implicitWidth() const { return mImplicitWidth; }
  void setImplicitWidth(qint32 v);
  qint32 implicitHeight() const { return mImplicitHeight; }
  void setImplicitHeight(qint32 v);
  qint32 width() const { return mWindow->width(); }
  void setWidth(qint32 v) { setImplicitWidth(v); }
  qint32 height() const { return mWindow->height(); }
  void setHeight(qint32 v) { setImplicitHeight(v); }
  qreal devicePixelRatio() const { return mWindow->devicePixelRatio(); }
  QObject* screen() const;
  void setScreen(QObject* screen);
  QColor color() const { return mColor; }
  void setColor(const QColor& color);
  Region* mask() const { return mMask; }
  void setMask(Region* mask);
  SurfaceFormat* surfaceFormat() const { return mSurfaceFormat; }
  QQmlListProperty<QObject> data();

  QScreen* targetScreen() const;
  void updateHitTest();

signals:
  void visibleChanged();
  void implicitWidthChanged();
  void implicitHeightChanged();
  void widthChanged();
  void heightChanged();
  void devicePixelRatioChanged();
  void screenChanged();
  void colorChanged();
  void maskChanged();
  void updatesEnabledChanged();
  void windowConnected();
  void closed();
  void resourcesLost();

protected:
  // Subclasses place and flag the window; called whenever an input changes.
  virtual void updateGeometry() = 0;
  virtual Qt::WindowFlags windowFlags() const = 0;
  void scheduleUpdate();
  void applyNow();
  void applyMask();
  virtual bool clickThroughAlways() const { return false; }
  // Layer-shell background / bottom: under every app window, over Explorer's desktop.
  virtual bool belowWindows() const { return false; }
  virtual bool isBackgroundLayer() const { return false; }
  // Whether the window takes the keyboard when it opens (a layer surface's keyboardFocus).
  virtual bool takesKeyboard() const { return false; }
  // Whether it keeps the keyboard while shown (Exclusive): no other window may take it.
  virtual bool holdsKeyboard() const { return false; }

  QQuickWindow* mWindow = nullptr;
  bool mComplete = false;

private:
  bool mVisible = true;
  bool mUpdateQueued = false;
  qint32 mImplicitWidth = 0;
  qint32 mImplicitHeight = 0;
  QColor mColor = Qt::white;
  QPointer<QObject> mScreen;
  mutable QPointer<QScreen> mOutput; // where it opened, when it names no screen
  QString mLoggedPlace; // what the log last said about where it is
  QPointer<QScreen> mWatchedScreen; // its screen, whose size and scale it follows
  QPointer<Region> mMask;
  SurfaceFormat* mSurfaceFormat;
  bool mUpdatesEnabled = true;
  bool mClickThrough = false;
  QList<QObject*> mData;
};

// Quickshell's TransformWatcher: `transform` changes whenever b moves relative to a,
// that is when any item between them (b and its ancestors, up to a or the window)
// moves, resizes or is reparented. Bindings that read it re-run mapToItem, which on
// its own is evaluated once: popups anchor to a bar widget this way.
class TransformWatcher : public QObject {
  Q_OBJECT
  Q_PROPERTY(QQuickItem* a READ a WRITE setA NOTIFY aChanged)
  Q_PROPERTY(QQuickItem* b READ b WRITE setB NOTIFY bChanged)
  Q_PROPERTY(QQuickItem* commonParent READ commonParent WRITE setCommonParent NOTIFY commonParentChanged)
  Q_PROPERTY(QVariant transform READ transform NOTIFY transformChanged)

public:
  explicit TransformWatcher(QObject* parent = nullptr): QObject(parent) {}
  QQuickItem* a() const { return mA; }
  QQuickItem* b() const { return mB; }
  QQuickItem* commonParent() const { return mCommon; }
  void setA(QQuickItem* item);
  void setB(QQuickItem* item);
  void setCommonParent(QQuickItem* item);
  QVariant transform() const { return mGeneration; }

signals:
  void aChanged();
  void bChanged();
  void commonParentChanged();
  void transformChanged();

private:
  void rewatch();
  void bump();
  QPointer<QQuickItem> mA, mB, mCommon;
  QList<QMetaObject::Connection> mConnections;
  int mGeneration = 0;
};

// `Item.QsWindow.window`: the Quickshell window an item is shown in.
class QsWindowAttached : public QObject {
  Q_OBJECT
  Q_PROPERTY(QObject* window READ window NOTIFY windowChanged)
  Q_PROPERTY(QQuickItem* contentItem READ contentItem NOTIFY windowChanged)
  QML_ATTACHED(QsWindowAttached)

public:
  explicit QsWindowAttached(QQuickItem* item);
  static QsWindowAttached* qmlAttachedProperties(QObject* object);

  QObject* window() const;
  QQuickItem* contentItem() const;
  Q_INVOKABLE QPointF itemPosition(QQuickItem* item) const;
  Q_INVOKABLE QRectF itemRect(QQuickItem* item) const;

signals:
  void windowChanged();

private:
  QPointer<QQuickItem> mItem;
};

class PanelWindow : public ProxyWindowBase {
  Q_OBJECT
  Q_PROPERTY(winakase::qs::EdgeGroup* anchors READ anchors CONSTANT)
  Q_PROPERTY(winakase::qs::MarginGroup* margins READ margins CONSTANT)
  Q_PROPERTY(qint32 exclusiveZone READ exclusiveZone WRITE setExclusiveZone NOTIFY exclusiveZoneChanged)
  Q_PROPERTY(int exclusionMode READ exclusionMode WRITE setExclusionMode NOTIFY exclusionModeChanged)
  Q_PROPERTY(bool aboveWindows MEMBER mAboveWindows NOTIFY aboveWindowsChanged)
  Q_PROPERTY(bool focusable MEMBER mFocusable NOTIFY focusableChanged)

public:
  explicit PanelWindow(QObject* parent = nullptr);
  ~PanelWindow() override;

  EdgeGroup* anchors() const { return mAnchors; }
  MarginGroup* margins() const { return mMargins; }
  qint32 exclusiveZone() const { return mExclusiveZone; }
  void setExclusiveZone(qint32 v);
  int exclusionMode() const { return mExclusionMode; }
  void setExclusionMode(int v);

signals:
  void exclusiveZoneChanged();
  void exclusionModeChanged();
  void aboveWindowsChanged();
  void focusableChanged();

protected:
  void updateGeometry() override;
  Qt::WindowFlags windowFlags() const override;
  bool clickThroughAlways() const override;
  bool belowWindows() const override;
  bool isBackgroundLayer() const override;
  bool takesKeyboard() const override;
  bool holdsKeyboard() const override;

private:
  WlrLayershell* layershell() const;
  void updateAppBar(const QRect& geometry);

  EdgeGroup* mAnchors;
  MarginGroup* mMargins;
  qint32 mExclusiveZone = 0;
  int mExclusionMode = ExclusionMode::Auto;
  bool mAboveWindows = true;
  bool mFocusable = false;
  std::unique_ptr<AppBar> mAppBar;
};

class PopupRect : public QObject {
  Q_OBJECT
  Q_PROPERTY(qint32 x MEMBER x NOTIFY changed)
  Q_PROPERTY(qint32 y MEMBER y NOTIFY changed)
  Q_PROPERTY(qint32 width MEMBER width NOTIFY changed)
  Q_PROPERTY(qint32 height MEMBER height NOTIFY changed)
public:
  using QObject::QObject;
  qint32 x = 0, y = 0, width = 0, height = 0;
signals:
  void changed();
};

class PopupAnchor : public QObject {
  Q_OBJECT
  Q_PROPERTY(QObject* window MEMBER window NOTIFY changed)
  Q_PROPERTY(QQuickItem* item MEMBER item NOTIFY changed)
  Q_PROPERTY(winakase::qs::PopupRect* rect READ rect CONSTANT)
  Q_PROPERTY(int edges MEMBER edges NOTIFY changed)
  Q_PROPERTY(int gravity MEMBER gravity NOTIFY changed)
  Q_PROPERTY(int adjustment MEMBER adjustment NOTIFY changed)
public:
  explicit PopupAnchor(QObject* parent = nullptr);
  PopupRect* rect() const { return mRect; }
  QPointer<QObject> window;
  QPointer<QQuickItem> item;
  int edges = 0, gravity = 0, adjustment = 0;
signals:
  void changed();
  void anchoring();
private:
  PopupRect* mRect;
};

class PopupWindow : public ProxyWindowBase {
  Q_OBJECT
  Q_PROPERTY(QObject* parentWindow READ parentWindow WRITE setParentWindow NOTIFY parentWindowChanged)
  Q_PROPERTY(qint32 relativeX MEMBER mRelativeX NOTIFY parentWindowChanged)
  Q_PROPERTY(qint32 relativeY MEMBER mRelativeY NOTIFY parentWindowChanged)
  Q_PROPERTY(winakase::qs::PopupAnchor* anchor READ anchor CONSTANT)
  Q_PROPERTY(bool grabFocus MEMBER mGrabFocus NOTIFY parentWindowChanged)

public:
  explicit PopupWindow(QObject* parent = nullptr);
  QObject* parentWindow() const { return mAnchor->window; }
  void setParentWindow(QObject* w);
  PopupAnchor* anchor() const { return mAnchor; }

signals:
  void parentWindowChanged();

protected:
  void updateGeometry() override;
  Qt::WindowFlags windowFlags() const override;

private:
  PopupAnchor* mAnchor;
  qint32 mRelativeX = 0, mRelativeY = 0;
  bool mGrabFocus = false;
};

class FloatingWindow : public ProxyWindowBase {
  Q_OBJECT
  Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged)
  Q_PROPERTY(QSize minimumSize READ minimumSize WRITE setMinimumSize NOTIFY sizeLimitsChanged)
  Q_PROPERTY(QSize maximumSize READ maximumSize WRITE setMaximumSize NOTIFY sizeLimitsChanged)

public:
  explicit FloatingWindow(QObject* parent = nullptr);
  QString title() const { return mWindow->title(); }
  void setTitle(const QString& t);
  QSize minimumSize() const { return mWindow->minimumSize(); }
  void setMinimumSize(const QSize& s);
  QSize maximumSize() const { return mWindow->maximumSize(); }
  void setMaximumSize(const QSize& s);

signals:
  void titleChanged();
  void sizeLimitsChanged();

protected:
  void updateGeometry() override;
  Qt::WindowFlags windowFlags() const override;

private:
  bool mPlaced = false;
};

} // namespace winakase::qs
