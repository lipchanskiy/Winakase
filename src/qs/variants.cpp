#include "variants.h"

#include <QJSValue>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlListReference>
#include <QSequentialIterable>

namespace winakase::qs {

namespace {

// The model's values, whatever QML handed over: a JS array, a list property, a C++ list.
QVariantList valuesOf(const QVariant& model) {
  QVariant v = model;
  if (v.metaType() == QMetaType::fromType<QJSValue>()) v = v.value<QJSValue>().toVariant();
  if (v.metaType() == QMetaType::fromType<QQmlListReference>()) {
    const auto list = v.value<QQmlListReference>();
    QVariantList values;
    for (qsizetype i = 0; i < list.count(); i++) values << QVariant::fromValue(list.at(i));
    return values;
  }
  if (v.metaType() == QMetaType::fromType<QVariantList>()) return v.toList();
  if (v.canConvert<QVariantList>()) return v.value<QVariantList>();
  if (v.canConvert<QSequentialIterable>()) {
    QVariantList values;
    for (const QVariant& item : v.value<QSequentialIterable>()) values << item;
    return values;
  }
  return {};
}

bool same(const QVariant& a, const QVariant& b) {
  QObject* oa = a.metaType().flags().testFlag(QMetaType::PointerToQObject) ? a.value<QObject*>() : nullptr;
  QObject* ob = b.metaType().flags().testFlag(QMetaType::PointerToQObject) ? b.value<QObject*>() : nullptr;
  if (oa || ob) return oa == ob;
  return a == b;
}

} // namespace

Variants::Variants(QObject* parent) : QObject(parent) {}

Variants::~Variants() { clear(); }

void Variants::setModel(const QVariant& model) {
  mModel = model;
  emit modelChanged();
  update();
}

void Variants::setDelegate(QQmlComponent* delegate) {
  if (delegate == mDelegate) return;
  clear();
  mDelegate = delegate;
  emit delegateChanged();
  update();
}

QList<QObject*> Variants::instances() const {
  QList<QObject*> list;
  for (const auto& i : mInstances) {
    if (i.object) list << i.object;
  }
  return list;
}

void Variants::componentComplete() {
  mComplete = true;
  update();
}

void Variants::clear() {
  for (auto& i : mInstances) {
    if (i.object) i.object->deleteLater();
  }
  const bool had = !mInstances.isEmpty();
  mInstances.clear();
  if (had) emit instancesChanged();
}

QObject* Variants::create(const QVariant& value) {
  QQmlContext* context = mDelegate->creationContext() ? mDelegate->creationContext() : qmlContext(this);
  QObject* object = mDelegate->beginCreate(context);
  if (!object) {
    qWarning("Variants: the delegate could not be made: %s", qPrintable(mDelegate->errorString()));
    return nullptr;
  }
  if (object->metaObject()->indexOfProperty("modelData") >= 0) mDelegate->setInitialProperties(object, {{QStringLiteral("modelData"), value}});
  object->setParent(this);
  QQmlEngine::setObjectOwnership(object, QQmlEngine::CppOwnership);
  mDelegate->completeCreate();
  return object;
}

void Variants::update() {
  if (!mComplete || !mDelegate) return;
  const QVariantList values = valuesOf(mModel);
  QList<Instance> next;
  QList<Instance> old = mInstances;
  bool changed = old.size() != values.size();
  const bool first = mInstances.isEmpty();
  int made = 0;
  for (const QVariant& value : values) {
    // An instance for this value already: kept, in its new place.
    auto found = std::find_if(old.begin(), old.end(), [&](const Instance& i) { return i.object && same(i.value, value); });
    if (found != old.end()) {
      changed = changed || found != old.begin();
      next << *found;
      old.erase(found);
      continue;
    }
    changed = true;
    made++;
    next << Instance{value, create(value)};
  }
  for (auto& gone : old) {
    if (gone.object) gone.object->deleteLater();
  }
  if (!first && (made || !old.isEmpty()))
    qInfo("variants: %lld kept, %d made, %lld destroyed (%s)", static_cast<long long>(next.size() - made), made, static_cast<long long>(old.size()),
          next.isEmpty() || !next.first().object ? "-" : next.first().object->metaObject()->className());
  mInstances = next;
  if (changed) emit instancesChanged();
}

} // namespace winakase::qs
