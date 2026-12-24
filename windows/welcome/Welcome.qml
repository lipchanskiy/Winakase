import QtQuick
import QtQuick.Window

// The first start. In Tokyo Night, Omarchy's first theme: the user has chosen none yet.
Window {
  id: root
  title: "Winakase"
  width: 760
  height: content.implicitHeight + 64
  minimumWidth: width; maximumWidth: width
  minimumHeight: content.implicitHeight + 64; maximumHeight: content.implicitHeight + 64
  visible: true
  color: "#1a1b26"
  flags: Qt.Window | Qt.CustomizeWindowHint | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
  onClosing: choice.leave()

  readonly property color text: "#c0caf5"
  readonly property color dim: "#8c94b8"
  readonly property color accent: "#7aa2f7"
  readonly property string mono: choice.font
  // The rows the keyboard walks: the choices there are, then the two buttons.
  readonly property var rows: [choice.needsGit ? "git" : "", "wallpapers", choice.installed ? "signIn" : "", choice.installed ? "updates" : "", "start", "leave"].filter(r => r !== "")
  property int at: rows.indexOf("start")

  function press(row) {
    if (row === "start") choice.start()
    else if (row === "leave") choice.leave()
    else choice[row] = !choice[row]
  }

  component Fact: Row {
    property string head
    property string body
    width: parent.width
    spacing: 16
    Text { width: 150; text: head; color: root.accent; font.family: root.mono; font.pixelSize: 14 }
    Text { width: parent.width - 166; text: body; color: root.text; font.family: root.mono; font.pixelSize: 14; wrapMode: Text.WordWrap; lineHeight: 1.15 }
  }

  component Choice: Rectangle {
    id: line
    property string name
    property string label
    property string note
    readonly property bool on: choice[name]
    readonly property bool current: root.rows[root.at] === name
    visible: root.rows.indexOf(name) >= 0
    width: parent.width
    height: visible ? 44 : 0
    color: current ? "#292e42" : "transparent"
    Accessible.role: Accessible.CheckBox
    Accessible.name: label
    Accessible.checked: on
    Rectangle {
      x: 12; anchors.verticalCenter: parent.verticalCenter
      width: 16; height: 16; color: "transparent"
      border { width: 2; color: line.on ? root.accent : root.dim }
      Rectangle { anchors { fill: parent; margins: 4 } color: root.accent; visible: line.on }
    }
    Column {
      x: 44; anchors.verticalCenter: parent.verticalCenter
      Text { text: line.label; color: root.text; font.family: root.mono; font.pixelSize: 14 }
      Text { text: line.note; color: root.dim; font.family: root.mono; font.pixelSize: 11 }
    }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onEntered: root.at = root.rows.indexOf(line.name); onClicked: root.press(line.name) }
  }

  component Button: Rectangle {
    id: button
    property string name
    property string label
    readonly property bool current: root.rows[root.at] === name
    width: caption.implicitWidth + 40
    height: 40
    color: current ? root.accent : "transparent"
    border { width: 2; color: current ? root.accent : "#3b4261" }
    Accessible.role: Accessible.Button
    Accessible.name: label
    Accessible.onPressAction: root.press(name)
    Text { id: caption; anchors.centerIn: parent; text: button.label; color: button.current ? root.color : root.text; font.family: root.mono; font.pixelSize: 14; font.bold: button.current }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onEntered: root.at = root.rows.indexOf(button.name); onClicked: root.press(button.name) }
  }

  Item {
    anchors.fill: parent
    focus: true
    Keys.onPressed: event => {
      const step = { [Qt.Key_Down]: 1, [Qt.Key_J]: 1, [Qt.Key_Right]: 1, [Qt.Key_Tab]: 1, [Qt.Key_Up]: -1, [Qt.Key_K]: -1, [Qt.Key_Left]: -1, [Qt.Key_Backtab]: -1 }[event.key]
      if (step) root.at = Math.max(0, Math.min(root.rows.length - 1, root.at + step))
      else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) root.press(root.rows[root.at])
      else if (event.key === Qt.Key_Escape) choice.leave()
      else return
      event.accepted = true
    }

    Column {
      id: content
      x: 40; y: 32
      width: parent.width - 80
      spacing: 14

      Row {
        spacing: 18
        Image { source: choice.mark; sourceSize: Qt.size(48, 48); width: 48; height: 48 }
        Column {
          anchors.verticalCenter: parent.verticalCenter
          Text { text: "Winakase"; color: root.text; font.family: root.mono; font.pixelSize: 22; font.bold: true }
          Text { text: "The Omarchy desktop, on Windows"; color: root.dim; font.family: root.mono; font.pixelSize: 13 }
        }
      }

      Text { text: "While it runs"; color: root.dim; font.family: root.mono; font.pixelSize: 12; topPadding: 6 }
      Fact { head: "Your windows"; body: "are tiled side by side, a few per workspace. Super + 1…0 changes the workspace. Super is the Windows key." }
      Fact { head: "The taskbar"; body: "makes way for a bar at the top. Tray icons and notifications are there." }
      Fact { head: "The Windows key"; body: "has Omarchy's shortcuts. Super + Space opens the menu; Learn › Keybindings lists them all. Super + L still locks." }

      Text { text: "Whenever you want out"; color: root.dim; font.family: root.mono; font.pixelSize: 12; topPadding: 6 }
      Fact { head: "For now"; body: "System › Quit Winakase in the menu. Every window goes back where it was, and the taskbar returns." }
      Fact { head: "For good"; body: "Remove › Winakase in the menu, or winakase uninstall in a terminal. It puts back how Windows looked." }

      Rectangle { width: parent.width; height: 1; color: "#3b4261" }
      Column {
        width: parent.width
        Choice { name: "git"; label: "Install Git for Windows"; note: "Its bash runs Omarchy's commands. For you only, with winget. Without it some keys do nothing." }
        Choice { name: "wallpapers"; label: "Download Omarchy's wallpapers"; note: "About 80 MB from Omarchy's repository on GitHub." }
        Choice { name: "signIn"; label: "Start when I sign in"; note: "Windows Settings › Apps › Startup changes it later." }
        Choice { name: "updates"; label: "Keep Winakase up to date"; note: "Asks GitHub once a day. winakase rollback goes back a version." }
      }

      Row {
        spacing: 12
        topPadding: 4
        Button { name: "start"; label: "Start" }
        Button { name: "leave"; label: "Not now" }
      }
    }
  }
}
