import QtQuick

// Anchors place and size an item by their targets' geometry: a width set by two lines follows
// where they are, a centred item's place follows its own size, and margins move it.
// expect: Binding loop: field.width -> label.width (anchors.left) -> field.width
// expect: Binding loop: tag.implicitWidth -> tag.text (a Text's size follows its text and font) -> tag.x -> tag.width (anchors.centerIn) -> tag.implicitWidth (its implicit size, as its size isn't set)
// expect: Binding loop: pad.anchors -> pad.anchors.leftMargin -> pad.width -> pad.x -> pad.anchors (anchor margins)
// qt: QQuickAnchors leftMargin
// qt: Rectangle width
// qt: Text text
Item {
    id: root

    width: 300
    height: 200

    Rectangle {
        id: label
        width: field.width / 3
        height: 10
    }
    Rectangle {
        id: field
        anchors.left: label.right
        anchors.right: parent.right
        height: 10
    }
    Text {
        id: tag
        anchors.centerIn: parent
        text: "at " + tag.x
    }
    Rectangle {
        id: pad
        anchors.left: parent.left
        anchors.leftMargin: pad.width
        width: pad.x
        height: 10
    }
}
