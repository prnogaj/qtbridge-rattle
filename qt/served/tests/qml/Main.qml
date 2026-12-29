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

    property var heard: []

    Connections {
        target: Other

        function onHeard(word, size, on, count, last) {
            root.heard.push([word, size, on, count, last].join("|"));
        }
        function onQuiet() {
            root.heard.push("quiet");
        }
    }
    Repeater {
        id: letters

        model: Other.letters

        delegate: Letter {}
    }
    Repeater {
        id: sizes

        model: Other.sizes

        delegate: Size {}
    }

    component Letter: Item {
        required property string letter
        required property int at
    }
    component Size: Item {
        required property real at
    }

    Image {
        id: picture

        cache: false
    }

    property int fails: 0

    function check(ok, what) {
        console.log((ok ? "ok   " : "FAIL ") + what);
        if (!ok)
            fails++;
    }

    // The wake-ups come after onCompleted, each as an event of its own.
    Timer {
        property int turns: 0

        interval: 10
        repeat: true
        running: true
        onTriggered: {
            const all = root.told.length === 3 && Other.timesWoken === 2;
            if (!all && ++turns < 500)
                return;
            stop();
            root.check(root.told.slice(1).join() === "true|0|0|woken,true|0|0|woken",
                       "a wake-up from a thread and one from the program");
            root.check(Other.timesWoken === 2, "and two of the other object");
            console.log(root.fails ? "FAILED" : "ALL PASSED");
            Qt.exit(root.fails ? 1 : 0);
        }
    }

    Component.onCompleted: {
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
        check(Other.word === "a" && Other.halfSize === 0.5, "object! gives string and double properties")
        Other.word = "xyz"
        check(Other.word === "xyz" && letters.count === 3, "a written string, and a model that starts over")
        check((letters.itemAt(2) as Letter).letter === "z" && (letters.itemAt(2) as Letter).at === 2, "roles, and a renamed one")
        Other.halfSize = 2.5
        check(sizes.count === 1 && (sizes.itemAt(0) as Size).at === 2.5, "a second model's row changes")
        check(Other.hear("w", 1.5, true, -3) === "w" && root.heard.join() === "w|1.5|true|-3|-1,quiet",
              "a method with four arguments, a signal with five and one with none")
        check(Other.isEven(4) && !Other.isEven(-3), "a renamed method that gives a bool")
        check(Every.picture(), "a picture is published, and one that is too short isn't")
        picture.source = "image://rattle/dot"
        check(picture.status === Image.Ready && picture.implicitWidth === 2, "and QML shows it")
        check(Every.run("/bin/echo", "ab c") === "ab c\n|", "a program runs, and its output is read")
        check(Every.run("/bin/echo", "abcdefgh") === "abcdef|gh\n", "piece by piece")
        check(Every.run("/usr/bin/yes", "x") === "x\nx\nx\n|x\nx\nx\n", "one that never ends is ended")
        check(Every.run("/bin/echo", "a\0b") === "none", "but not with a zero byte in an argument")
        check(Every.run("no/such", "x") === "none" && Every.run("", "x") === "none", "one that isn't there doesn't start")
        Every.nudge()
        Other.stir()
        Other.stir()
        check(root.told.length === 1 && Other.timesWoken === 0, "a wake-up doesn't come inside a call")
    }
}
