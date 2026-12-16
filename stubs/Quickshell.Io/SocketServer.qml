import QtQml
QtObject {
  property string path
  property bool active: false
  property Component handler
  property var parser
  signal read(string data)
}
