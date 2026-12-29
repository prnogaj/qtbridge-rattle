import QtQml
import tracer

// Checks a build of the tracer through the bridge: a render returns at once and runs in passes on a
// worker thread, a newer render or cancel() stops an older one, and finished() ends the last.
// Run it in the program's place with RB_LOAD_QML (`bazel test //demos/tracer:all` does). Exits 1
// on any failure.
QtObject {
    id: root

    property int failures: 0
    property var finishes: []
    property int firstFrame: -1
    property bool begun: false

    function check(ok, what) {
        if (!ok) {
            failures++;
            console.log("FAIL", what);
        } else {
            console.log("ok  ", what);
        }
    }

    function finish() {
        check(finishes.length === 1, "finished() comes once, for the render that wasn't cancelled");
        const job = finishes[0];
        check(job.scene === "room" && job.renderer === "fast", "finished() names the scene and the renderer");
        check(job.width === 160 && job.height === 90 && job.seconds >= 0, "and the size and the time");
        check(!Tracer.busy && Tracer.status === "Done", "the tracer is idle again");
        check(Tracer.passes === 4 && Tracer.pass === 4, "after its fourth pass");
        check(Tracer.imageWidth === 160 && Tracer.imageHeight === 90, "whose picture has the full size");
        check(Tracer.frame === root.firstFrame + 4, "each pass is a frame, after the one render() gave");
        check(Tracer.seconds === job.seconds && Tracer.seconds > 0, "seconds is the render's time");
        console.log(failures ? failures + " FAILED" : "ALL PASSED");
        Qt.exit(failures ? 1 : 0);
    }

    property Connections listener: Connections {
        target: Tracer
        // The first render is of no scene, and ends at once.
        function onBusyChanged() {
            if (Tracer.busy || root.begun || Tracer.status === "Ready")
                return;
            root.begun = true;
            root.check(Tracer.status === "No scene is called nowhere" && Tracer.frame === 0,
                       "a scene that doesn't exist gives no picture, and says so");
            root.begin();
        }
        function onFinished(scene, renderer, width, height, seconds) {
            root.finishes.push({ scene, renderer, width, height, seconds });
            // Let a stray finished() of the cancelled render show up before checking.
            root.settle.restart();
        }
    }

    property Timer settle: Timer {
        interval: 500
        onTriggered: root.finish()
    }

    property Timer timeout: Timer {
        interval: 120000
        running: true
        onTriggered: {
            console.log("FAIL no render finished in two minutes");
            Qt.exit(1);
        }
    }

    Component.onCompleted: {
        check(!Tracer.busy && Tracer.status === "Ready", "the tracer starts idle");
        check(Tracer.examplesDir.length > 0, "examplesDir names a folder");
        check(Tracer.render("room", "fast", 8, 8) === Tracer.frame && !Tracer.busy, "a size below 16 x 9 is refused");
        Tracer.render("nowhere", "fast", 160, 90);
        check(Tracer.busy, "render() of an unknown scene starts, too");
    }

    function begin() {
        const before = Tracer.frame;
        check(Tracer.render("room", "plain", 160, 90) === before, "render() gives the frame before its first pass");
        check(Tracer.busy && Tracer.pass === 0, "render() returns at once, busy");
        Tracer.cancel();
        check(!Tracer.busy && Tracer.status === "Cancelled", "cancel() stops it");
        firstFrame = Tracer.render("room", "fast", 160, 90);
    }
}
