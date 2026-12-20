import QtQuick
import QtQuick.Controls

ApplicationWindow {
    id: window
    visible: true
    width: 960
    height: 640
    minimumWidth: 640
    minimumHeight: 420
    title: qsTr("Orbit")
    color: palette.window

    SystemPalette { id: palette }

    Column {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            width: parent.width
            height: 52
            color: palette.base
            border.color: palette.mid

            TextField {
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 12 }
                text: directoryModel.path
                selectByMouse: true
                onAccepted: directoryModel.path = text
                background: Rectangle {
                    color: palette.window
                    radius: 8
                    border.color: palette.mid
                }
            }
        }

        ListView {
            id: contents
            width: parent.width
            height: parent.height - 52
            model: directoryModel
            clip: true

            delegate: ItemDelegate {
                required property string name
                required property bool isDirectory
                required property bool isReadable
                width: contents.width
                height: 36
                text: (isDirectory ? "▰  " : "▱  ") + name + (isReadable ? "" : "  ·  unreadable")
                onClicked: if (isDirectory) directoryModel.path += "/" + name
            }

            Label {
                anchors.centerIn: parent
                visible: directoryModel.errorString.length > 0 || directoryModel.rowCount() === 0
                text: directoryModel.errorString.length > 0 ? directoryModel.errorString : qsTr("This folder is empty")
                color: palette.placeholderText
            }
        }
    }
}
