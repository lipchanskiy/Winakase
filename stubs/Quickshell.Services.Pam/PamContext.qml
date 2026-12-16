import QtQml
QtObject {
  property string config
  property string configDirectory
  property string user
  property bool active: false
  property bool responseRequired: false
  property bool responseVisible: false
  property string message
  property bool messageIsError: false
  signal completed(int result)
  signal error(int error)
  signal pamMessage()
  function start() { return false }
  function abort() {}
  function respond(response) {}
}
