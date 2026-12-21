import QtQml

QtObject {
    id: root

    property var order: []

    property Connections watch: Connections {
        target: probe
        function onValueChanged() {
            root.order.push("value");
            probe.poke();
        }
        function onPinged(count) { root.order.push("ping " + count) }
    }

    // run() ends the program, but in "order", which reports, and "init-after-exec", which quits.
    Component.onCompleted: {
        probe.run(probe.value, probe.spot, rows.data(rows.index(0, 0), Qt.UserRole));
        probe.report(order.join(", "));
        Qt.quit();
    }
}
