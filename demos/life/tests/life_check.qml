import QtQml
import life

// Checks a build of Life through the bridge: properties, writes, methods, signals and the model.
// Run it in the program's place with RB_LOAD_QML (`bazel test //demos/life:all` does). Exits 1 on
// any failure.
QtObject {
    id: root

    property int failures: 0
    property var events: []

    function check(ok, what) {
        if (!ok) {
            failures++;
            console.log("FAIL", what);
        } else {
            console.log("ok  ", what);
        }
    }

    // Roles: alive, age, trail.
    function roleAt(index, role) {
        return Life.cells.data(Life.cells.index(index, 0), Qt.UserRole + role);
    }

    function aliveAt(index) {
        return roleAt(index, 0);
    }

    property Connections listener: Connections {
        target: Life
        function onExtinct(generation) { root.events.push("extinct " + generation) }
        function onSettled(generation, period) { root.events.push("settled " + generation + " " + period) }
    }

    Component.onCompleted: {
        Life.resize(16, 12);
        check(Life.columns === 16 && Life.rows === 12, "resize sets columns and rows");
        check(Life.cells.rowCount() === 16 * 12, "the model has a row per cell");

        Life.clear();
        check(Life.population === 0 && Life.generation === 0, "clear empties the board");

        Life.paint(5, true);
        check(Life.population === 1 && aliveAt(5) === true, "paint(int, bool) sets a cell");
        Life.toggle(6);
        check(Life.population === 2, "toggle(int) flips a cell");
        Life.toggle(6);

        Life.step();
        check(Life.generation === 1 && Life.population === 0, "a lone cell dies");
        check(Life.deaths === 1 && Life.births === 0, "births and deaths are counted");
        check(roleAt(5, 1) === 0 && roleAt(5, 2) === 1, "a cell that died has age 0 and starts a trail");
        check(events.indexOf("extinct 1") >= 0, "extinct(int) is emitted, before step() returns");

        // A 2x2 block is a still Life.
        for (const i of [17, 18, 33, 34])
            Life.paint(i, true);
        Life.step();
        check(Life.population === 4, "a block survives");
        check(roleAt(17, 1) === 2 && roleAt(17, 2) === 0, "its cells are two generations old, with no trail");
        check(roleAt(5, 2) === 2, "and the trail of the cell that died grows");
        check(events.indexOf("settled 2 1") >= 0, "settled(int, int) reports a still life");

        Life.place("glider");
        check(Life.population === 5 && Life.generation === 0, "place(string) puts a glider");
        for (let i = 0; i < 4; i++)
            Life.step();
        check(Life.population === 5 && Life.generation === 4, "a glider keeps its five cells");

        Life.place("no such pattern");
        check(Life.population === 5, "an unknown pattern changes nothing");

        Life.wrap = false;
        check(Life.wrap === false, "wrap can be written");
        Life.wrap = true;
        check(Life.wrap === true, "and written back");

        Life.randomize(0.5);
        check(Life.population > 192 * 0.3 && Life.population < 192 * 0.7, "randomize(double) fills about half");

        console.log(failures ? failures + " FAILED" : "ALL PASSED");
        Qt.exit(failures ? 1 : 0);
    }
}
