// A control and a text that get less room than what is in them.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Window {
    width: 600
    height: 400
    minimumWidth: 160
    minimumHeight: 200
    visible: true

    RowLayout {
        anchors { left: parent.left; right: parent.right }

        // expect: wrong: squeezed.qml:17 Button is narrower than what is in it at 160x200; a minimum width of
        Button {
            text: "A button with a long label"
            Layout.fillWidth: true
        }
    }
    // expect: wrong: squeezed.qml:23 Text is lower than what is in it at 160x200; a minimum width of
    Text {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 40
        text: "This text wraps, and in a narrow window it takes more lines than fit in the height it has."
        wrapMode: Text.WordWrap
        font.pixelSize: 14
    }
}
