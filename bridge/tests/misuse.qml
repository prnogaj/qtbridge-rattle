// misuse.c makes Probe and Rows by hand, with no declarations, so qmllint knows nothing of the
// module that they join.
// qmllint disable import unqualified
import QtQml
import misuse

QtObject {
    id: root

    property var order: []

    property Connections watch: Connections {
        target: Probe
        function onValueChanged() {
            root.order.push("value");
            Probe.poke();
        }
        function onPinged(count) { root.order.push("ping " + count) }
    }

    // run() ends the program, but in "order", which reports, and "init-after-exec", which quits.
    Component.onCompleted: {
        Probe.run(Probe.value, Probe.spot, Rows.data(Rows.index(0, 0), Qt.UserRole));
        Probe.report(order.join(", "));
        Qt.quit();
    }
}
