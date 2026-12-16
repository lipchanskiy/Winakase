import QtQml
QtObject {
  property var menu
  // Quickshell's is an ObjectModel; until the tray has a backend there are no entries,
  // and an empty array is the model a Repeater reads as empty.
  property var children: []
}
