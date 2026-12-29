import QtQuick
import VerifyLayout
import tracer

// The states of the tracer's window whose layout is proved, besides the one it opens in.
LayoutStates {
    id: states

    // What to do when the small render is done.
    property var next: () => {}

    Connections {
        target: Tracer

        function onFinished() {
            states.next();
            states.ready = true;
        }
    }

    // Before a render's first pass. This one takes far longer than the check looks at it.
    function rendering() {
        waitFor("Rendering Room");
        window.renderer = "plain";
        window.size = "1920x1080";
        window.render();
    }

    // A finished render.
    function picture() {
        waitFor("Done  ·  160 × 90");
        small();
    }

    // Beside Embree's picture.
    function comparing() {
        waitFor("EMBREE  ·  ");
        next = () => press("Compare with Embree");
        small();
    }

    // A render that was stopped before its first pass, with the picture before it.
    function cancelled() {
        waitFor("Cancelled  ·  previous picture");
        next = () => {
            window.render();
            Tracer.cancel();
        };
        small();
    }

    readonly property var small: () => {
        ready = false;
        window.scene = "stairs";
        window.size = "160x90";
        window.render();
    }
}
