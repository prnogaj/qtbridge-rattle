import QtQuick
import QtQuick.Controls.Basic

// What Tab reaches: controls that don't refuse it, and items with activeFocusOnTab.
// expect: Tab doesn't reach this Button
// expect: Tab doesn't reach this TextInput
// expect: Only a pointer can use this MouseArea: Tab reaches neither it nor what it is in
// tab: save name code tile
Item {
    Column {
        Button {
            id: save
            text: "Save"
        }
        Button {
            id: quiet
            text: "Refuses focus"
            focusPolicy: Qt.NoFocus
        }
        TextField {
            id: name
        }
        TextInput {
            id: plain
            width: 40
        }
        TextInput {
            id: code
            width: 40
            activeFocusOnTab: true
        }
        // Tab reaches this one, whose keys do what a click does.
        Rectangle {
            id: tile
            width: 20
            height: 20
            activeFocusOnTab: true
            Keys.onSpacePressed: tile.color = "red"

            MouseArea {
                anchors.fill: parent
                onClicked: tile.color = "red"
            }
        }
        Rectangle {
            id: spot
            width: 20
            height: 20

            MouseArea {
                anchors.fill: parent
                onClicked: spot.color = "red"
            }
        }
    }
}
