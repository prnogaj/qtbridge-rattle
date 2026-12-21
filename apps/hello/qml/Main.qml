import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The smallest bridge program: one object, `hello`, which src/main.rt makes and exposes.
ApplicationWindow {
    id: root

    property string note: ""

    width: 420
    height: 240
    visible: true
    title: "Hello from " + hello.backend

    Connections {
        target: hello

        function onMilestone(clicks) {
            root.note = clicks + " clicks!";
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        spacing: 12

        Button {
            text: "Clicked " + hello.clicks + " times"
            Layout.alignment: Qt.AlignHCenter
            onClicked: hello.click()
        }
        Button {
            text: "Reset"
            Layout.alignment: Qt.AlignHCenter
            onClicked: {
                hello.reset();
                root.note = "";
            }
        }
        Label {
            text: root.note
            Layout.alignment: Qt.AlignHCenter
        }
    }
}
