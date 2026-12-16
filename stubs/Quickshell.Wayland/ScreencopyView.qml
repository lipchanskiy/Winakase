import QtQuick
Item {
  property var captureSource
  property bool live: false
  property bool paintCursor: false
  property bool hasContent: false
  property size sourceSize
  function captureFrame() {}
}
