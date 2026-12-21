import QtQuick

// One number with a label, in a card.
Card {
    id: root

    property string label
    property int value
    property color accent: Theme.text

    implicitHeight: 74

    Column {
        anchors {
            left: parent.left
            leftMargin: 18
            verticalCenter: parent.verticalCenter
        }
        spacing: 4

        SectionLabel {
            text: root.label
        }
        Text {
            text: root.value.toLocaleString(Qt.locale("en_US"), "f", 0)
            textFormat: Text.PlainText
            color: root.accent
            font {
                pixelSize: 28
                weight: Font.DemiBold
            }
        }
    }
}
