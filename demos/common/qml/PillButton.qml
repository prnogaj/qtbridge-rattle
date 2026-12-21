import QtQuick
import QtQuick.Templates as T

// A rounded button with hover and press states. Tab gives it focus, and Space or Enter presses it.
// Clicking doesn't take focus, so a window's own keys keep working.
T.AbstractButton {
    id: root

    property bool primary: false
    property color accent: Theme.mint
    readonly property bool lit: primary || checked

    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: 40
    leftPadding: 16
    rightPadding: 16
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    scale: down ? 0.97 : 1

    Keys.onReturnPressed: root.click()
    Keys.onEnterPressed: root.click()

    Behavior on scale { NumberAnimation { duration: 90 } }

    contentItem: Text {
        text: root.text
        color: root.lit ? "#071318" : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font {
            pixelSize: 14
            weight: Font.DemiBold
        }
    }

    background: Rectangle {
        radius: height / 2
        color: root.lit ? (root.down ? Qt.darker(root.accent, 1.25) : root.hovered ? Qt.lighter(root.accent, 1.08) : root.accent)
                        : (root.down ? "#1d2742" : root.hovered ? "#18213a" : "#131b30")
        border.color: root.visualFocus ? Theme.text : root.lit ? "transparent" : root.hovered ? "#33415f" : Theme.cardBorder
        border.width: root.visualFocus ? 2 : 1

        Behavior on color { ColorAnimation { duration: 120 } }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
