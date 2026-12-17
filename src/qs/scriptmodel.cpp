#include "scriptmodel.h"

#include <QJSValueIterator>

namespace winakase::qs {

namespace {

// Equal in structure: the same plain values, or arrays and objects with equal members.
bool structurallyEqual(const QJSValue& a, const QJSValue& b, int depth = 0) {
  if (a.strictlyEquals(b)) return true;
  if (depth > 32 || !a.isObject() || !b.isObject() || a.isCallable() || b.isCallable()) return false;
  if (a.isQObject() || b.isQObject() || a.isArray() != b.isArray()) return false;
  int count = 0;
  for (QJSValueIterator it(a); it.hasNext();) {
    it.next();
    if (!b.hasOwnProperty(it.name()) || !structurallyEqual(it.value(), b.property(it.name()), depth + 1)) return false;
    ++count;
  }
  for (QJSValueIterator it(b); it.hasNext();) {
    it.next();
    --count;
  }
  return count == 0;
}

} // namespace

bool ScriptModel::same(const QJSValue& a, const QJSValue& b) const {
  if (a.strictlyEquals(b)) return true;
  const QJSValue x = !mKey.isEmpty() && a.hasProperty(mKey) ? a.property(mKey) : a;
  const QJSValue y = !mKey.isEmpty() && b.hasProperty(mKey) ? b.property(mKey) : b;
  return mMode == 0 ? x.strictlyEquals(y) : structurallyEqual(x, y);
}

// Turns the rows into `next` by removes, moves and inserts, so a row whose value is in
// both keeps its delegate. Lists here are a bar's worth: quadratic is fine.
bool ScriptModel::update(const QList<QJSValue>& next) {
  mUpdating = true;
  bool changed = false;
  auto inNext = [&](const QJSValue& v) {
    for (const QJSValue& n : next)
      if (same(v, n)) return true;
    return false;
  };
  // Gone rows first, from the end so the indexes stay right.
  for (int i = int(mValues.size()) - 1; i >= 0; --i) {
    if (inNext(mValues.at(i))) continue;
    int first = i;
    while (first > 0 && !inNext(mValues.at(first - 1))) --first;
    beginRemoveRows({}, first, i);
    mValues.remove(first, i - first + 1);
    endRemoveRows();
    changed = true;
    i = first;
  }
  for (int i = 0; i < next.size(); ++i) {
    int found = -1;
    for (int j = i; j < mValues.size(); ++j) {
      if (same(mValues.at(j), next.at(i))) {
        found = j;
        break;
      }
    }
    if (found == i) continue;
    if (found > i) {
      beginMoveRows({}, found, found, {}, i);
      mValues.move(found, i);
      endMoveRows();
    } else {
      beginInsertRows({}, i, i);
      mValues.insert(i, next.at(i));
      endInsertRows();
    }
    changed = true;
  }
  // Rows kept as the same row whose value is a new object: hand over the new one.
  for (int i = 0; i < mValues.size(); ++i) {
    if (mValues.at(i).strictlyEquals(next.at(i))) continue;
    mValues[i] = next.at(i);
    emit dataChanged(index(i), index(i), {Qt::UserRole});
    changed = true;
  }
  mUpdating = false;
  if (mStaged) {
    const QList<QJSValue> staged = *mStaged;
    mStaged.reset();
    changed |= update(staged);
  }
  return changed;
}

void ScriptModel::setValues(const QList<QJSValue>& values) {
  if (mUpdating) { // set again from a delegate while rows change: after this change
    mStaged = values;
    return;
  }
  if (update(values)) emit valuesChanged();
}

void ScriptModel::setObjectProp(const QString& key) {
  if (key == mKey) return;
  mKey = key;
  emit objectPropChanged();
}

void ScriptModel::setComparisonMode(int mode) {
  if (mode == mMode) return;
  mMode = mode;
  emit comparisonModeChanged();
}

int ScriptModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(mValues.size()); }

QVariant ScriptModel::data(const QModelIndex& index, int role) const {
  if (role != Qt::UserRole || !index.isValid() || index.row() >= mValues.size()) return {};
  return mValues.at(index.row()).toVariant(QJSValue::RetainJSObjects);
}

QHash<int, QByteArray> ScriptModel::roleNames() const { return {{Qt::UserRole, "modelData"}}; }

} // namespace winakase::qs
