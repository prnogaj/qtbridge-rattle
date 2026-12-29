import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import tally

// One object, `Tally`, whose program is proved: see src/main.rt.
ApplicationWindow {
    width: 420
    height: 240
    minimumWidth: 320
    minimumHeight: 180
    visible: true
    title: "Tally"

    ColumnLayout {
        anchors.centerIn: parent
        spacing: 12

        Label {
            text: Tally.count + (Tally.full ? ", and full" : "")
            font.pixelSize: 32
            Layout.alignment: Qt.AlignHCenter
        }
        RowLayout {
            spacing: 12

            Button {
                text: "Add 1"
                enabled: !Tally.full
                onClicked: Tally.add(1)
            }
            Button {
                text: "Add 30"
                enabled: !Tally.full
                onClicked: Tally.add(30)
            }
            Button {
                text: "Clear"
                onClicked: Tally.clear()
            }
        }
    }
}
