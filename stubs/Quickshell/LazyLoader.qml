import QtQml
QtObject {
  id: root
  property bool loading: false
  property bool active: false
  property bool activeAsync: false
  default property Component component
  property QtObject item: null
  onActiveChanged: _apply()
  Component.onCompleted: _apply()
  function _apply() {
    if (active && !item && component) item = component.createObject(root)
    else if (!active && item) { item.destroy(); item = null }
  }
}
