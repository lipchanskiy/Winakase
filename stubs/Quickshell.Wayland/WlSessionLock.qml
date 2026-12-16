import QtQml
QtObject {
  default property list<QtObject> data
  property bool locked: false
  property bool secure: false
  property Component surface
  signal lockStateChanged()
  signal secureStateChanged()
}
