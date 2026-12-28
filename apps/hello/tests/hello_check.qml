import QtQuick
import hello

// Drives `Hello` as qml/Main.qml would. Run a build of hello with RB_LOAD_QML set to this file
// (scripts/check_with_rustc.sh does). It prints ALL PASSED, and exits with 1 if a check fails.
Item {
    id: root

    property int milestones: 0
    property int lastMilestone: -1
    property int clickChanges: 0

    Connections {
        target: Hello

        function onMilestone(clicks) {
            root.milestones++;
            root.lastMilestone = clicks;
        }
        function onClicksChanged() {
            root.clickChanges++;
        }
    }

    Component.onCompleted: {
        let fails = 0
        function check(ok, what) {
            console.log((ok ? "ok   " : "FAIL ") + what)
            if (!ok) fails++
        }
        check(Hello.backend === "Rattle", "backend reads through its getter: " + Hello.backend)
        check(Hello.clicks === 0, "clicks starts at 0")
        for (let i = 0; i < 10; i++)
            Hello.click()
        check(Hello.clicks === 10, "ten clicks count ten")
        check(root.clickChanges === 10, "each click notifies clicksChanged")
        check(root.milestones === 1 && root.lastMilestone === 10, "milestone(10) is emitted once")
        Hello.reset()
        check(Hello.clicks === 0, "reset")
        console.log(fails ? "FAILED" : "ALL PASSED")
        Qt.exit(fails ? 1 : 0)
    }
}
