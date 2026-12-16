import QtQml
QtObject {
  property string path
  property bool isActive: false
  property bool isRegistered: false
  property var flow: null
  signal authenticationRequestStarted()
}
