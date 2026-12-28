import QtQuick

// The root's width follows the label's implicit width, which follows its text, which reads the
// box's width, which is the root's.
// expect: Binding loop: box.width -> root.width -> label.implicitWidth -> label.text (a Text's size follows its text and font) -> box.width
// qt: Nudged width
Item {
    id: root

    property int pad: 4

    width: label.implicitWidth + 2 * root.pad
    height: 40

    Rectangle {
        id: box
        width: root.width
        height: root.height / 2
    }
    Text {
        id: label
        text: "w " + box.width
    }
}
