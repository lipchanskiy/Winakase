import QtQml
import QtQml.Models
// Approximation: rebuilds a ListModel from `values` (Quickshell diffs instead).
ListModel {
  id: root
  property var values: []
  property string objectProp
  onValuesChanged: {
    clear()
    for (var i = 0; i < (values || []).length; i++) append({ value: values[i] })
  }
}
