import QtQml
// TODO: RegisterHotKey / low-level hook in winakase-wm.
QtObject {
  property string name
  property string appid: "quickshell"
  property string description
  property string triggerDescription
  signal pressed()
  signal released()
}
