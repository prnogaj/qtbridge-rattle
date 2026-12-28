import QtQuick

// childrenRect follows the children's geometry, and a Row places each child after the ones before
// it: a child that fills its parent, or one whose width follows a later sibling's place, makes a
// loop.
// expect: Binding loop: box.childrenRect -> label.height (childrenRect follows its children's geometry) -> box.height (anchors.fill) -> box.implicitHeight (its implicit size, as its size isn't set) -> box.childrenRect
// expect: Binding loop: lead.width -> tail.x -> lead.width (a positioner places its children by their sizes)
// qt: Item implicitHeight
Item {
    Item {
        id: box
        implicitHeight: childrenRect.height

        Text {
            id: label
            anchors.fill: parent
            text: "fills its parent"
        }
    }
    Row {
        y: 40

        Rectangle {
            id: lead
            width: tail.x / 2
            height: 10
        }
        Rectangle {
            id: tail
            width: 10
            height: 10
        }
    }
}
