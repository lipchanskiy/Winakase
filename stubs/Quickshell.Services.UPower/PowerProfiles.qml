pragma Singleton
import QtQml
// TODO: Windows power plans / power mode overlay.
QtObject {
  property int profile: 1
  property bool hasPerformanceProfile: false
  property int degradationReason: 0
  property var holds: []
}
