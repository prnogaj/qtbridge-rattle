import QtQuick
import QtQuick.Templates as T
import common

// A scene to pick: a picture of it, and its name. Tab gives it focus, and Space or Enter picks it.
T.AbstractButton {
    id: root

    property url picture
    readonly property int edge: checked || visualFocus ? 2 : 1

    implicitHeight: 86
    focusPolicy: Qt.TabFocus
    hoverEnabled: true

    Keys.onReturnPressed: root.click()
    Keys.onEnterPressed: root.click()

    background: Rectangle {
        radius: 12
        color: Theme.card
        border {
            color: root.visualFocus ? Theme.text : root.checked ? Theme.mint : root.hovered ? "#33415f" : Theme.cardBorder
            width: root.edge
        }
    }

    contentItem: Item {
        Image {
            anchors {
                fill: parent
                margins: root.edge
            }
            source: root.picture
            sourceSize.width: 240
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            opacity: root.checked ? 1 : 0.75
        }

        Rectangle {
            anchors {
                left: parent.left
                bottom: parent.bottom
                margins: 6
            }
            width: name.implicitWidth + 14
            height: 22
            radius: 11
            color: "#cc0a0e1a"

            Text {
                id: name

                anchors.centerIn: parent
                text: root.text
                color: Theme.text
                font {
                    pixelSize: 12
                    weight: Font.DemiBold
                }
            }
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
