import QtQml
QtObject {
  property string path
  property bool connected: false
  property var parser
  property string splitMarker
  signal read(string data)
  signal error(var error)
  function write(data) {}
  function flush() {}
}
