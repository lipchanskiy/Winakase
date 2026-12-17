#pragma once

#include <QAbstractListModel>
#include <QJSValue>
#include <QList>
#include <QtQml/qqmlregistration.h>

namespace winakase::qs {

// Quickshell's ScriptModel: a model over a script array that, when the array is replaced,
// keeps the rows whose value is still there. A view's delegates live on through a change
// (a bar widget and its open panel survive a settings save) instead of all being rebuilt.
class ScriptModel : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(QList<QJSValue> values READ values WRITE setValues NOTIFY valuesChanged)
  // Objects with this property are the same row when it is equal, whatever else changed.
  Q_PROPERTY(QString objectProp READ objectProp WRITE setObjectProp NOTIFY objectPropChanged)
  // 0: the same object only; 1 (Quickshell's default): equal in structure.
  Q_PROPERTY(int comparisonMode READ comparisonMode WRITE setComparisonMode NOTIFY comparisonModeChanged)

 public:
  using QAbstractListModel::QAbstractListModel;

  QList<QJSValue> values() const { return mValues; }
  void setValues(const QList<QJSValue>& values);
  QString objectProp() const { return mKey; }
  void setObjectProp(const QString& key);
  int comparisonMode() const { return mMode; }
  void setComparisonMode(int mode);

  int rowCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  QHash<int, QByteArray> roleNames() const override;

 signals:
  void valuesChanged();
  void objectPropChanged();
  void comparisonModeChanged();

 private:
  bool same(const QJSValue& a, const QJSValue& b) const;
  bool update(const QList<QJSValue>& next);

  QList<QJSValue> mValues;
  QString mKey;
  int mMode = 1;
  bool mUpdating = false;
  std::optional<QList<QJSValue>> mStaged;
};

} // namespace winakase::qs
