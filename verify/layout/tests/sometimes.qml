// An item that shows only when there is room: what it does then isn't proved, and the report says so.
import QtQuick

Window {
    id: root

    width: 300
    height: 200
    minimumWidth: 300
    minimumHeight: 200
    visible: true

    // expect: not proved: sometimes.qml:14 Rectangle shows at some sizes and not at others
    Rectangle {
        visible: root.width > 1000
        width: 100
        height: 20
    }
}
