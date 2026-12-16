pragma Singleton
import QtQml
QtObject {
  property var defaultAdapter: null
  property QtObject adapters: QtObject { property var values: [] }
  property QtObject devices: QtObject { property var values: [] }
}
