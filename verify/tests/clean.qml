pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// Patterns close to a loop that aren't one.
Item {
    id: root

    // A function that calls itself, and one that only a handler calls.
    function factorial(n: int): int {
        return n <= 1 ? 1 : n * factorial(n - 1)
    }
    function grow() {
        root.extra = root.extra + column.height
    }

    property int extra: factorial(3)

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

    // A wrapping Text that fills a layout follows the layout's width; the layout's height follows
    // the Text's.
    ColumnLayout {
        id: layout
        anchors.fill: parent

        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: "Wraps to the layout's width"
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: width / 2
        }
    }
    // A child with a preferred width of its own: the layout doesn't read its implicit width.
    RowLayout {
        id: strip

        Text {
            text: "w " + strip.width
            Layout.preferredWidth: 80
        }
        MouseArea {
            implicitWidth: 10
            implicitHeight: 10
            activeFocusOnTab: true
            onClicked: root.grow()
            Keys.onSpacePressed: root.grow()
        }
    }
    // A Row's first child may read its own place, which follows no sibling.
    Row {
        y: 200

        Text {
            text: "at " + x
        }
        Rectangle {
            width: 10
            height: 10
        }
    }
    // Anchored top and bottom, an item still takes its implicit width, and its height follows
    // the parent's, which is set.
    Text {
        id: side
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        text: "height " + side.height
    }
    // Anchored by its left, its place doesn't follow its own width.
    Rectangle {
        id: tab
        anchors.left: parent.left
        width: tab.x + 10
        height: 10
    }
    // An item may size to its children when they don't follow it.
    Item {
        id: holder
        implicitWidth: childrenRect.width
        implicitHeight: childrenRect.height

        Rectangle {
            x: 4
            width: 20
            height: 20
        }
    }
    // A component whose height follows its width, with a height of its own to read.
    Card {
        id: note
        height: 40
        width: note.height * 2
        text: "Some words that wrap"
    }
    // Delegates that follow a parent with a size of its own, and a view that doesn't follow them.
    Column {
        width: 100
        Repeater {
            model: 2
            Rectangle {
                width: parent.width
                height: 10
            }
        }
    }
    ListView {
        id: list
        height: 50
        model: 2
        delegate: Component {
            Text {
                width: list.width
                height: list.height / 2
                text: "in a view"
            }
        }
    }
    // A Loader with a size of its own: its item follows it, and it doesn't follow the item.
    Loader {
        width: 50
        height: 20
        sourceComponent: Rectangle {
            implicitWidth: parent.width / 2
        }
    }
    // A child that fills a ColumnLayout's width has the layout's, which is set, though its own
    // implicit width follows its width, as a Column's with a Text as wide as itself does.
    ColumnLayout {
        width: 100

        Column {
            id: masthead
            Layout.fillWidth: true

            Text {
                width: masthead.width
                wrapMode: Text.WordWrap
                text: "As wide as the column"
            }
        }
    }
}
