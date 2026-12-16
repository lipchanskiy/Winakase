pragma Singleton
import QtQml
QtObject {
  property bool onBattery: false
  // A UPowerDevice: an object with change signals, so Connections can target it.
  property QtObject displayDevice: QtObject {
    property bool ready: false
    property bool isPresent: false
    property bool isLaptopBattery: false
    property real percentage: 0
    property int state: 0
    property real timeToEmpty: 0
    property real timeToFull: 0
    property real energy: 0
    property real energyCapacity: 0
    property real changeRate: 0
    property string iconName: ""
  }
  property QtObject devices: QtObject { property var values: [] }
}
