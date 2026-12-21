import QtQuick
import QtQuick.Controls.Basic as Basic

// A labelled slider that shows its value. Tab gives it focus, and the arrow keys move it.
Column {
    id: root

    property string label
    property string unit
    property alias from: slider.from
    property alias to: slider.to
    property alias value: slider.value
    property alias stepSize: slider.stepSize
    property color accent: Theme.mint

    spacing: 6

    Item {
        width: parent.width
        height: 18

        Text {
            text: root.label
            color: Theme.textDim
            font.pixelSize: 13
        }
        Text {
            anchors.right: parent.right
            text: Math.round(slider.value) + root.unit
            textFormat: Text.PlainText
            color: Theme.text
            font {
                pixelSize: 13
                weight: Font.DemiBold
            }
        }
    }

    Basic.Slider {
        id: slider

        width: parent.width
        height: 24
        snapMode: Basic.Slider.SnapAlways
        focusPolicy: Qt.TabFocus
        Accessible.name: root.label

        background: Rectangle {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: slider.availableWidth
            height: 6
            radius: 3
            color: "#1b2440"

            Rectangle {
                width: slider.visualPosition * parent.width
                height: parent.height
                radius: 3
                color: root.accent
            }
        }

        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: 18
            height: 18
            radius: 9
            color: slider.pressed ? Qt.lighter(root.accent, 1.2) : "#e6eaf2"
            border {
                color: slider.visualFocus ? Theme.sky : root.accent
                width: 3
            }
        }
    }
}
