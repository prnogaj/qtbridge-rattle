// Every kind of layout the checker knows, in a window that holds at each size.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Window {
    id: root

    width: 700
    height: 700
    minimumWidth: 500
    minimumHeight: 640
    visible: true

    component Box: Rectangle {
        implicitWidth: 40
        implicitHeight: 20
        color: "steelblue"
    }

    ColumnLayout {
        anchors {
            fill: parent
            margins: 10
        }
        spacing: 8

        // Two that grow in proportion to their preferred widths, one of them up to a limit.
        RowLayout {
            Box { Layout.fillWidth: true; Layout.preferredWidth: 50 }
            Box { Layout.fillWidth: true; Layout.preferredWidth: 100; Layout.maximumWidth: 400 }
            Box { Layout.leftMargin: 12; Layout.alignment: Qt.AlignBottom }
        }
        // More room than any of them takes.
        RowLayout {
            Layout.fillWidth: true
            Box {}
            Box { implicitWidth: 80; implicitHeight: 30 }
            Box {}
        }
        // Less room than they prefer.
        RowLayout {
            Box { Layout.fillWidth: true; Layout.preferredWidth: 600; Layout.minimumWidth: 100 }
            Box { Layout.fillWidth: true; Layout.preferredWidth: 900; Layout.minimumWidth: 200 }
        }
        GridLayout {
            columns: 3
            Repeater {
                model: 7
                Box { Layout.fillWidth: true }
            }
        }
        Text {
            text: "A text that wraps takes more lines, and so more height, the narrower the window is made to be."
            wrapMode: Text.WordWrap
            font.pixelSize: 16
            Layout.fillWidth: true
        }
        Flow {
            spacing: 6
            Layout.fillWidth: true
            Repeater {
                model: 9
                Box { implicitWidth: 70 }
            }
        }
        Row {
            spacing: 4
            Button { text: "One" }
            Button { text: "Two" }
            TextField { text: "Three" }
        }
        Grid {
            columns: 4
            spacing: 2
            Repeater {
                model: 10
                Box { width: Math.floor(root.width / 40) }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Box {
                id: left

                anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                width: Math.min(200, parent.width / 2 - 10)
            }
            Box {
                anchors { left: left.right; leftMargin: 5; right: parent.right; top: left.top }
            }
            // A layout that isn't in one gets room that none of its items takes, and spreads them.
            RowLayout {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                Box {}
                Box { implicitWidth: 80 }
                Box {}
            }
        }
    }
}
