// Contents that need more room than the window's minimum size leaves them.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Window {
    width: 600
    height: 400
    minimumWidth: 200
    minimumHeight: 100
    visible: true

    // expect: wrong: too_small.qml:15 Rectangle sticks out of the window sideways at 200x100; a minimum width of 499 would do
    // expect: wrong: too_small.qml:15 Rectangle and too_small.qml:20 Rectangle overlap at 200x100
    Rectangle {
        width: 500
        height: 40
    }
    // Over the first when the window is low.
    Rectangle {
        anchors { right: parent.right; bottom: parent.bottom }
        width: 30
        height: 80
    }
}
