#pragma once

// Quickshell core types (module `Quickshell`), re-implemented for Windows.

#include <QObject>
#include <QPointer>
#include <QQmlListProperty>
#include <QQuickItem>
#include <QScreen>
#include <QVariant>

namespace winakase::qs {

class ShellScreen : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString name READ name CONSTANT)
  Q_PROPERTY(QString model READ model CONSTANT)
  Q_PROPERTY(QString serialNumber READ serialNumber CONSTANT)
  Q_PROPERTY(qint32 x READ x NOTIFY geometryChanged)
  Q_PROPERTY(qint32 y READ y NOTIFY geometryChanged)
  Q_PROPERTY(qint32 width READ width NOTIFY geometryChanged)
  Q_PROPERTY(qint32 height READ height NOTIFY geometryChanged)
  Q_PROPERTY(qreal devicePixelRatio READ devicePixelRatio NOTIFY geometryChanged)
  Q_PROPERTY(qreal physicalPixelDensity READ physicalPixelDensity NOTIFY geometryChanged)
  Q_PROPERTY(qreal logicalPixelDensity READ logicalPixelDensity NOTIFY geometryChanged)

public:
  explicit ShellScreen(QScreen* screen, QObject* parent = nullptr);

  QScreen* screen() const { return mScreen; }
  QString name() const;
  QString model() const { return mScreen ? mScreen->model() : QString(); }
  QString serialNumber() const { return mScreen ? mScreen->serialNumber() : QString(); }
  qint32 x() const { return mScreen ? mScreen->geometry().x() : 0; }
  qint32 y() const { return mScreen ? mScreen->geometry().y() : 0; }
  qint32 width() const { return mScreen ? mScreen->geometry().width() : 0; }
  qint32 height() const { return mScreen ? mScreen->geometry().height() : 0; }
  qreal devicePixelRatio() const { return mScreen ? mScreen->devicePixelRatio() : 1.0; }
  qreal physicalPixelDensity() const { return mScreen ? mScreen->physicalDotsPerInch() / 25.4 : 0; }
  qreal logicalPixelDensity() const { return mScreen ? mScreen->logicalDotsPerInch() / 25.4 : 0; }

signals:
  void geometryChanged();

private:
  QPointer<QScreen> mScreen;
};

// The `Quickshell` singleton.
class QuickshellGlobal : public QObject {
  Q_OBJECT
  Q_PROPERTY(QList<QObject*> screens READ screens NOTIFY screensChanged)
  Q_PROPERTY(QString shellDir READ shellDir CONSTANT)
  Q_PROPERTY(QString shellRoot READ shellDir CONSTANT)
  Q_PROPERTY(QString configDir READ shellDir CONSTANT)
  Q_PROPERTY(qint32 processId READ processId CONSTANT)
  Q_PROPERTY(QString clipboardText READ clipboardText WRITE setClipboardText NOTIFY clipboardTextChanged)
  Q_PROPERTY(QString dataDir READ dataDir CONSTANT)
  Q_PROPERTY(QString stateDir READ stateDir CONSTANT)
  Q_PROPERTY(QString cacheDir READ cacheDir CONSTANT)

public:
  QuickshellGlobal(const QString& shellDir, const QString& home, QObject* parent = nullptr);

  static QuickshellGlobal* instance();
  ShellScreen* screenFor(QScreen* screen) const;

  QList<QObject*> screens() const;
  QString shellDir() const { return mShellDir; }
  qint32 processId() const;
  QString clipboardText() const;
  void setClipboardText(const QString& text);
  QString dataDir() const { return mHome + QStringLiteral("/.local/share/quickshell"); }
  QString stateDir() const { return mHome + QStringLiteral("/.local/state/quickshell"); }
  QString cacheDir() const { return mHome + QStringLiteral("/.cache/quickshell"); }

  Q_INVOKABLE QVariant env(const QString& name) const;
  Q_INVOKABLE void execDetached(const QVariant& context);
  Q_INVOKABLE QString iconPath(const QString& icon, const QVariant& fallbackOrCheck = {}) const;
  Q_INVOKABLE QString shellPath(const QString& path) const { return mShellDir + QLatin1Char('/') + path; }
  Q_INVOKABLE void reload(bool hard = false);
  Q_INVOKABLE void inhibitReloadPopup() {}

signals:
  void screensChanged();
  void clipboardTextChanged();
  void reloadCompleted();
  void reloadFailed(const QString& errorString);

private:
  void rebuildScreens(QScreen* gone = nullptr);

  QString mShellDir;
  QString mHome;
  QList<ShellScreen*> mScreens;
};

// `Region`: input / mask region. Only rectangles and item bounds for now.
class Region : public QObject {
  Q_OBJECT
  Q_PROPERTY(int shape MEMBER mShape NOTIFY changed)
  Q_PROPERTY(int intersection MEMBER mIntersection NOTIFY changed)
  Q_PROPERTY(QQuickItem* item MEMBER mItem NOTIFY changed)
  Q_PROPERTY(qint32 x MEMBER mX NOTIFY changed)
  Q_PROPERTY(qint32 y MEMBER mY NOTIFY changed)
  Q_PROPERTY(qint32 width MEMBER mWidth NOTIFY changed)
  Q_PROPERTY(qint32 height MEMBER mHeight NOTIFY changed)
  Q_PROPERTY(qint32 radius MEMBER mRadius NOTIFY changed)
  Q_PROPERTY(QQmlListProperty<winakase::qs::Region> regions READ regions)
  Q_CLASSINFO("DefaultProperty", "regions")

public:
  using QObject::QObject;

  QQmlListProperty<Region> regions();
  // Empty when the region and all children are empty (a click-through window).
  QRegion toRegion(QQuickItem* contentItem) const;
  bool isEmpty() const;

signals:
  void changed();

private:
  int mShape = 0;
  int mIntersection = 0;
  QPointer<QQuickItem> mItem;
  qint32 mX = 0, mY = 0, mWidth = 0, mHeight = 0, mRadius = 0;
  QList<Region*> mRegions;
};

class RegionShape : public QObject {
  Q_OBJECT
public:
  enum Enum { Rect = 0, Ellipse = 1 };
  Q_ENUM(Enum)
};

class Intersection : public QObject {
  Q_OBJECT
public:
  enum Enum { Combine = 0, Subtract = 1, Intersect = 2, Xor = 3 };
  Q_ENUM(Enum)
};

} // namespace winakase::qs
