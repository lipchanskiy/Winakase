pragma Singleton
import QtQml
QtObject {
  property var activeToplevel: null
  property QtObject toplevels: QtObject { property var values: [] }
}
