import QtQml

// Checks a build of the tracer through the bridge: a render returns at once and runs in passes on a
// worker thread, a newer render or cancel() stops an older one, and finished() ends the last.
// Run it in the program's place with RB_LOAD_QML (`bazel test //demos/tracer:all` does). Exits 1
// on any failure.
QtObject {
    id: root

    property int failures: 0
    property var finishes: []
    property int firstFrame: -1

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
        check(job.scene === "room" && job.renderer === "fast", "finished(Render) names the scene and the renderer");
        check(job.width === 160 && job.height === 90 && job.seconds >= 0, "and the size and the time");
        check(!tracer.busy && tracer.status === "Done", "the tracer is idle again");
        check(tracer.passes === 4 && tracer.pass === 4, "after its fourth pass");
        check(tracer.imageWidth === 160 && tracer.imageHeight === 90, "whose picture has the full size");
        check(tracer.frame === root.firstFrame + 4, "each pass is a frame, after the one render() gave");
        check(tracer.seconds === job.seconds && tracer.seconds > 0, "seconds is the render's time");
        console.log(failures ? failures + " FAILED" : "ALL PASSED");
        Qt.exit(failures ? 1 : 0);
    }

    property Connections listener: Connections {
        target: tracer
        // `render` is a Render gadget. Its fields are copied out: it belongs to the signal.
        function onFinished(render) {
            root.finishes.push({ scene: render.scene, renderer: render.renderer, width: render.width,
                                 height: render.height, seconds: render.seconds });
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
        check(!tracer.busy && tracer.status === "Ready", "the tracer starts idle");
        check(tracer.examplesDir.length > 0, "examplesDir names a folder");
        check(tracer.render("room", "fast", 8, 8) === tracer.frame && !tracer.busy, "a size below 16 x 9 is refused");
        const before = tracer.frame;
        check(tracer.render("room", "plain", 160, 90) === before, "render() gives the frame before its first pass");
        check(tracer.busy && tracer.pass === 0, "render() returns at once, busy");
        tracer.cancel();
        check(!tracer.busy && tracer.status === "Cancelled", "cancel() stops it");
        firstFrame = tracer.render("room", "fast", 160, 90);
    }
}
