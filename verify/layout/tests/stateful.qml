// Holds as it opens, but not in each of its states, which are in stateful_states.qml.
import QtQuick
import QtQuick.Controls.Basic

Window {
    id: root

    property bool open: false

    width: 300
    height: 200
    minimumWidth: 300
    minimumHeight: 200
    visible: true

    // expect: wrong in longText: stateful.qml:19 Text name sticks out of the window sideways at 300x200; a minimum width of
    // expect: wrong in same: it looks just as the window opens
    // expect: wrong in panel: stateful.qml:29 Rectangle sticks out of the window sideways at 300x200; a minimum width of 349 would do
    Text {
        id: name

        text: "Short"
    }
    Button {
        y: 40
        text: "Open"
        onClicked: root.open = true
    }
    Rectangle {
        visible: root.open
        y: 100
        width: 350
        height: 20
    }
    // layout: may overlap, as it lies over the panel's edge
    Rectangle {
        visible: root.open
        y: 110
        width: 100
        height: 30
    }
    // A picture of a panel that fits, drawn in proportion.
    Image {
        id: icon

        anchors { fill: parent; margins: 20; topMargin: 145 }
        fillMode: Image.PreserveAspectFit
        source: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'/>"
    }
    Rectangle {
        x: icon.x + (icon.width - icon.paintedWidth) / 2
        y: icon.y + (icon.height - icon.paintedHeight) / 2
        width: icon.paintedWidth
        height: icon.paintedHeight
    }
}
