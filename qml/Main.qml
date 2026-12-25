import QtQuick
import QtQuick.Controls

ApplicationWindow {
    id: window
    property int validationDisplayCount: contents.count
    property int validationDelegateCount: contents.contentItem.children.length
    property real validationScrollPosition: 0
    property real validationScrollOffset: contents.contentY - contents.originY
    onValidationScrollPositionChanged: contents.contentY = contents.originY + validationScrollPosition * Math.max(0, contents.contentHeight - contents.height)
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

            Row {
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 8 }
                spacing: 4
                Button { text: "←"; onClicked: directoryModel.back() }
                Button { text: "→"; onClicked: directoryModel.forward() }
                Button { text: "↑"; onClicked: directoryModel.parentDirectory() }
                Button { text: "⌂"; onClicked: directoryModel.home() }
                TextField {
                    width: parent.width - 210
                    anchors.verticalCenter: parent.verticalCenter
                    text: directoryModel.state === "loading" ? directoryModel.requestedPath : directoryModel.path
                    selectByMouse: true
                    onAccepted: directoryModel.setPath(text)
                    background: Rectangle {
                        color: palette.window
                        radius: 8
                        border.color: palette.mid
                    }
                }
                Button { text: "↻"; onClicked: directoryModel.refresh() }
            }
        }

        ListView {
            id: contents
            objectName: "contents"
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
                onClicked: if (isDirectory) directoryModel.enter(index)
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
