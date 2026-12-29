import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import hello

// The smallest bridge program: one object, `Hello`, which src/main.rt makes and exposes.
ApplicationWindow {
    id: root

    property string note: ""

    width: 420
    height: 240
    minimumWidth: 320
    minimumHeight: 180
    visible: true
    title: "Hello from " + Hello.backend

    Connections {
        target: Hello

        function onMilestone(clicks) {
            root.note = clicks + " clicks!";
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        spacing: 12

        Button {
            text: "Clicked " + Hello.clicks + " times"
            Layout.alignment: Qt.AlignHCenter
            onClicked: Hello.click()
        }
        Button {
            text: "Reset"
            Layout.alignment: Qt.AlignHCenter
            onClicked: {
                Hello.reset();
                root.note = "";
            }
        }
        Label {
            text: root.note
            Layout.alignment: Qt.AlignHCenter
        }
    }
}
