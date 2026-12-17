#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlParserStatus>
#include <QVariant>

namespace winakase::qs {

// Quickshell's Variants: one instance of the delegate per model value, given the value as
// `modelData`. A changed model keeps the instances of values still in it and only makes
// or destroys the others: a screen coming or going leaves the other screens' bars alone.
class Variants : public QObject, public QQmlParserStatus {
  Q_OBJECT
  Q_INTERFACES(QQmlParserStatus)
  Q_PROPERTY(QVariant model READ model WRITE setModel NOTIFY modelChanged)
  Q_PROPERTY(QQmlComponent* delegate READ delegate WRITE setDelegate NOTIFY delegateChanged)
  Q_PROPERTY(QList<QObject*> instances READ instances NOTIFY instancesChanged)
  Q_CLASSINFO("DefaultProperty", "delegate")

 public:
  explicit Variants(QObject* parent = nullptr);
  ~Variants() override;

  QVariant model() const { return mModel; }
  void setModel(const QVariant& model);
  QQmlComponent* delegate() const { return mDelegate; }
  void setDelegate(QQmlComponent* delegate);
  QList<QObject*> instances() const;

  void classBegin() override {}
  void componentComplete() override;

 signals:
  void modelChanged();
  void delegateChanged();
  void instancesChanged();

 private:
  struct Instance {
    QVariant value;
    QPointer<QObject> object;
  };
  void update();
  void scheduleUpdate();
  QObject* create(const QVariant& value);
  void clear();

  QVariant mModel;
  QPointer<QQmlComponent> mDelegate;
  QList<Instance> mInstances;
  bool mComplete = false;
  bool mUpdateQueued = false;
};

} // namespace winakase::qs
