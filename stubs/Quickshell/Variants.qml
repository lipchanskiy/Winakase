import QtQml
import QtQml.Models
// Quickshell Variants: one delegate instance per model entry, with `modelData` injected.
QtObject {
  id: root
  property var model: []
  default property Component delegate
  property list<QtObject> instances
  property Instantiator _instantiator: Instantiator {
    model: root.model
    delegate: root.delegate
    onObjectAdded: (index, object) => root._sync()
    onObjectRemoved: (index, object) => root._sync()
  }
  function _sync() {
    var list = []
    for (var i = 0; i < _instantiator.count; i++) list.push(_instantiator.objectAt(i))
    instances = list
  }
}
