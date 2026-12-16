import QtQuick
import Quickshell
import Quickshell.Services.SystemTray
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The apps in the notification area as one menu: a button on the bar, and a list of
// the apps with their icons. A click opens the app (what a click on its tray icon
// does), a right click shows the app's own menu.
BarWidget {
  id: root
  moduleName: "winakase.tray"

  property bool menuOpen: false
  readonly property color foreground: bar ? bar.foreground : Commons.Color.foreground

  // Explorer's own icons (volume, network, power) have widgets of their own on the bar.
  readonly property var apps: {
    var values = SystemTray.items.values
    var result = []
    for (var i = 0; i < values.length; i++) {
      var item = values[i]
      if (item.status === Status.Passive) continue
      if (String(item.id).indexOf("explorer") === 0) continue
      if (!item.icon) continue // a helper's invisible icon
      result.push(item)
    }
    return result
  }

  // The app's tooltip names it and says what it's up to ("Telegram Desktop (99)");
  // without one, the name it gives itself.
  function label(item) {
    return String(item.tooltipTitle || "").trim() || String(item.title || item.id || "")
  }

  visible: apps.length > 0
  implicitWidth: root.vertical ? root.barSize : button.implicitWidth
  implicitHeight: root.vertical ? button.implicitHeight : root.barSize

  BarIconButton {
    id: button
    anchors.centerIn: parent
    bar: root.bar
    text: ""
    onPressed: function(button) { root.menuOpen = !root.menuOpen }
  }

  PopupCard {
    id: popup
    anchorItem: root
    owner: root
    bar: root.bar
    open: root.menuOpen
    onOpenChanged: root.menuOpen = open
    contentWidth: popup.fittedContentWidth(Math.max(Style.space(220), list.widest + Style.space(40)), Style.space(420))
    contentHeight: popup.fittedContentHeight(list.implicitHeight, Style.space(520))

    Column {
      id: list
      width: parent.width
      property real widest: 0

      Repeater {
        model: root.apps
        delegate: Item {
          id: row
          required property var modelData
          width: list.width
          height: Style.spacing.popupRowHeight

          Component.onCompleted: list.widest = Math.max(list.widest, name.implicitWidth + Style.space(32))

          Rectangle {
            anchors.fill: parent
            radius: Style.cornerRadius
            color: rowMouse.containsMouse ? Style.hoverFill : "transparent"
          }

          Image {
            id: icon
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: Style.spacing.controlPaddingX
            width: Style.font.body + 4
            height: width
            sourceSize.width: Math.round(width * Screen.devicePixelRatio)
            sourceSize.height: Math.round(height * Screen.devicePixelRatio)
            fillMode: Image.PreserveAspectFit
            source: String(row.modelData.icon || "")
          }

          Text {
            id: name
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: icon.right
            anchors.leftMargin: Style.space(10)
            anchors.right: parent.right
            anchors.rightMargin: Style.spacing.controlPaddingX
            textFormat: Text.PlainText
            text: root.label(row.modelData)
            elide: Text.ElideRight
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.body
          }

          MouseArea {
            id: rowMouse
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
            cursorShape: Qt.PointingHandCursor
            // The right button on press, as Omarchy's tray takes it: its release never
            // comes back as a click here.
            onPressed: function(mouse) {
              if (mouse.button !== Qt.RightButton) return
              root.menuOpen = false
              row.modelData.display(null, 0, 0)
            }
            onClicked: function(mouse) {
              if (mouse.button === Qt.RightButton) return
              root.menuOpen = false
              if (mouse.button === Qt.MiddleButton) row.modelData.secondaryActivate()
              else row.modelData.activate()
            }
          }
        }
      }
    }
  }
}
