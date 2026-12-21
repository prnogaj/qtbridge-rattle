pragma ComponentBehavior: Bound
import QtQuick

// A row of choices. It shows `value` as picked, and says which choice was clicked with
// picked(choice); its owner then sets `value`, which stays a binding.
Row {
    id: root

    property var options: []   // [[label, value], ...]
    property var value
    property color accent: Theme.mint

    signal picked(var choice)

    spacing: 8

    Repeater {
        model: root.options

        PillButton {
            required property var modelData

            text: modelData[0]
            implicitHeight: 34
            checked: root.value === modelData[1]
            accent: root.accent
            onClicked: root.picked(modelData[1])
        }
    }
}
