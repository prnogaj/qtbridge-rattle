import QtQml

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
        return life.cells.data(life.cells.index(index, 0), Qt.UserRole + role);
    }

    function aliveAt(index) {
        return roleAt(index, 0);
    }

    property Connections listener: Connections {
        target: life
        function onExtinct(generation) { root.events.push("extinct " + generation) }
        function onSettled(generation, period) { root.events.push("settled " + generation + " " + period) }
    }

    Component.onCompleted: {
        life.resize(16, 12);
        check(life.columns === 16 && life.rows === 12, "resize sets columns and rows");
        check(life.cells.rowCount() === 16 * 12, "the model has a row per cell");

        life.clear();
        check(life.population === 0 && life.generation === 0, "clear empties the board");

        life.paint(5, true);
        check(life.population === 1 && aliveAt(5) === true, "paint(int, bool) sets a cell");
        life.toggle(6);
        check(life.population === 2, "toggle(int) flips a cell");
        life.toggle(6);

        life.step();
        check(life.generation === 1 && life.population === 0, "a lone cell dies");
        check(life.deaths === 1 && life.births === 0, "births and deaths are counted");
        check(roleAt(5, 1) === 0 && roleAt(5, 2) === 1, "a cell that died has age 0 and starts a trail");
        check(events.indexOf("extinct 1") >= 0, "extinct(int) is emitted, before step() returns");

        // A 2x2 block is a still life.
        for (const i of [17, 18, 33, 34])
            life.paint(i, true);
        life.step();
        check(life.population === 4, "a block survives");
        check(roleAt(17, 1) === 2 && roleAt(17, 2) === 0, "its cells are two generations old, with no trail");
        check(roleAt(5, 2) === 2, "and the trail of the cell that died grows");
        check(events.indexOf("settled 2 1") >= 0, "settled(int, int) reports a still life");

        life.place("glider");
        check(life.population === 5 && life.generation === 0, "place(string) puts a glider");
        for (let i = 0; i < 4; i++)
            life.step();
        check(life.population === 5 && life.generation === 4, "a glider keeps its five cells");

        life.place("no such pattern");
        check(life.population === 5, "an unknown pattern changes nothing");

        life.wrap = false;
        check(life.wrap === false, "wrap can be written");
        life.wrap = true;
        check(life.wrap === true, "and written back");

        life.randomize(0.5);
        check(life.population > 192 * 0.3 && life.population < 192 * 0.7, "randomize(double) fills about half");

        console.log(failures ? failures + " FAILED" : "ALL PASSED");
        Qt.exit(failures ? 1 : 0);
    }
}
