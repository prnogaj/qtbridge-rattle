import QtQuick

// Patterns close to a loop that aren't one.
Item {
    id: root

    width: 400
    height: 300

    // A Column with a width of its own: its wrapping Text follows it, and it follows the Text's
    // height only.
    Column {
        id: column
        width: root.width / 2
        spacing: 4

        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "Wraps to the column's width"
        }
        Rectangle {
            width: column.width
            height: 20
        }
    }
    // A child may read the Row's size for what doesn't size it.
    Row {
        id: row
        y: column.height

        Rectangle {
            width: 30
            height: 30
            color: row.width > 50 ? "red" : "blue"
        }
        Repeater {
            model: 3
            delegate: Rectangle {
                width: root.width / 10
                height: 10
            }
        }
    }
    // Filling the root, whose size is its own.
    Item {
        anchors.fill: parent

        Text {
            id: label
            x: label.width
            text: "at " + root.width
        }
    }
}
