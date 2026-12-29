// A width that a function works out, which the checker doesn't read: it holds, but isn't proved.
import QtQuick

Window {
    id: root

    function half(): real {
        return root.width / 2;
    }

    width: 300
    height: 200
    minimumWidth: 300
    minimumHeight: 200
    visible: true

    // expect: not proved: beyond.qml:19 Rectangle sticks out of the window sideways (it doesn't at
    // expect: no equation for: beyond.qml:19 Rectangle's width
    Rectangle {
        width: root.half()
        height: 20
    }
}
