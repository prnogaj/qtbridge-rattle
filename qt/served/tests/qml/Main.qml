import QtQuick
import every

// Checks each kind of member that a served object can have. It exits with 1 if a check fails.
Item {
    id: root

    property var told: []
    property int resets: 0
    property int nameChanges: 0

    Connections {
        target: Every

        function onTold(a, b, c, d) {
            root.told.push([a, b, c, d].join("|"));
        }
        function onNameChanged() {
            root.nameChanges++;
        }
    }
    Connections {
        target: Every.numbers

        function onModelReset() {
            root.resets++;
        }
    }
    Repeater {
        id: rows

        model: Every.numbers

        delegate: Numbered {}
    }

    component Numbered: Item {
        required property real value
        required property string label
    }

    Component.onCompleted: {
        let fails = 0
        function check(ok, what) {
            console.log((ok ? "ok   " : "FAIL ") + what)
            if (!ok) fails++
        }
        check(Every.name === "" && Every.ratio === 0.25 && !Every.on, "string, double and bool are read")
        Every.name = "zażółć ∀"
        check(Every.name === "zażółć ∀" && root.nameChanges === 1, "a string is written, in UTF-8")
        Every.name = ""
        check(Every.name === "", "and an empty one")
        Every.ratio = -1e300
        Every.on = true
        check(Every.ratio === -1e300 && Every.on, "double and bool are written")
        Every.ratio = NaN
        check(isNaN(Every.ratio), "NaN too")
        check(Every.unanswered === 0, "a read without an answer gives the default")
        check(Every.join("a", "ß") === "aß", "two strings in, one out")
        check(Every.same(2.5) === 2.5, "a double in and out")
        Every.all(true, -2147483648, 0.5, "four")
        check(root.told.join() === "true|-2147483648|0.5|four", "a signal with four arguments")
        check(Every.wrong() === false && root.told.length === 1, "a signal with the wrong arguments isn't emitted")
        check(rows.count === 1 && (rows.itemAt(0) as Numbered).value === 0.5, "a model's rows and roles")
        Every.grow()
        check(rows.count === 3 && root.resets === 1, "a reset model asks for its rows again")
        check((rows.itemAt(2) as Numbered).label === "row", "a string role")
        check(Every.words.rowCount() === 0, "a second model, with fewer rows than none, is empty")
        check(Other.seven === 7, "a second object")
        console.log(fails ? "FAILED" : "ALL PASSED")
        Qt.exit(fails ? 1 : 0)
    }
}
