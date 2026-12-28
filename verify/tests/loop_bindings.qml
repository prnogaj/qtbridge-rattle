import QtQuick

// Two bindings that read each other.
// expect: Binding loop: a.width -> b.width -> a.width
// qt: Rectangle width
Item {
    Rectangle {
        id: a
        width: b.width + 1
        height: 10
    }
    Rectangle {
        id: b
        width: a.width - 1
        height: 10
    }
}
