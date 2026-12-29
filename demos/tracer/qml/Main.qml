pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import common
import tracer

// A viewer for Rattle's verified ray Tracer. The backend (`Tracer`, from src/main.rt) renders on its
// own threads and publishes each pass as image://rattle/render; this file only shows them.
Window {
    id: root

    readonly property string examples: "file://" + Tracer.examplesDir + "/"
    readonly property var scenes: [["Room", "room"], ["Stairs", "stairs"], ["Town", "town"], ["Hall", "hall"], ["Desk", "desk"]]
    property string scene: "room"
    property string renderer: "fast"
    property string size: "960x540"
    // The scene and size of the render whose picture is shown. Its passes before the last are
    // smaller than the size it was asked for.
    property string shownScene: ""
    property size shownSize: Qt.size(0, 0)
    // The latest render's, until its first pass comes and they become the shown ones.
    property string pendingScene: ""
    property size pendingSize: Qt.size(0, 0)
    property bool compare: false
    property bool started: false
    // Tracer.frame when the latest render started. The pictures after it are that render's.
    property int firstFrame: 0
    readonly property bool latestPicture: Tracer.frame > firstFrame
    // While the latest render works toward its first pass, the older picture is hidden. If the
    // render ends without one, cancelled or failed, the older picture shows again.
    readonly property bool hasPicture: latestPicture || (!Tracer.busy && Tracer.frame > 0)

    function render() {
        const [w, h] = size.split("x").map(Number);
        started = true;
        // The frame before the render's first, read as the older render was stopped.
        firstFrame = Tracer.render(scene, renderer, w, h);
        // Set after: render() delivers its notifications as it returns, before firstFrame is set,
        // and they must find the shown render's scene and size here still.
        pendingScene = scene;
        pendingSize = Qt.size(w, h);
        // A first pass that came in the meantime shows now with them.
        showPending();
    }

    function showPending() {
        if (Tracer.frame > firstFrame) {
            shownScene = pendingScene;
            shownSize = pendingSize;
        }
    }

    function sceneTitle(name: string): string {
        return name.charAt(0).toUpperCase() + name.slice(1);
    }

    function format(seconds: real): string {
        if (seconds < 10)
            return seconds.toFixed(2) + " s";
        if (seconds < 120)
            return seconds.toFixed(1) + " s";
        const total = Math.round(seconds);
        return Math.floor(total / 60) + " min " + total % 60 + " s";
    }

    // A label over the comparison.
    component Badge: Text {
        color: Theme.text
        style: Text.Outline
        styleColor: "#000"
        font {
            pixelSize: 11
            letterSpacing: 1.6
            bold: true
        }
    }

    width: 1480
    height: 920
    minimumWidth: 1200
    minimumHeight: 820
    visible: true
    title: "Verified Ray Tracer · Rattle × Qt Quick"
    color: Theme.background

    Component.onCompleted: {
        if (Qt.application.arguments.indexOf("--autoplay") >= 0)
            render();
    }

    ListModel {
        id: renders
    }

    Connections {
        target: Tracer

        // A pass of the latest render: from its first, the render's scene and size are the shown ones.
        function onFrameChanged() {
            root.showPending();
        }

        function onFinished(scene, renderer, width, height, seconds) {
            renders.insert(0, { scene, renderer, wide: width, high: height, seconds });
        }
    }

    Backdrop {
        anchors.fill: parent
    }

    RowLayout {
        anchors {
            fill: parent
            margins: 24
        }
        spacing: 24

        // ---- The picture ----
        Rectangle {
            id: viewport

            radius: Theme.radius
            color: "#070b16"
            border.color: Theme.cardBorder
            Layout.fillWidth: true
            Layout.fillHeight: true

            // The render at full size, scaled to fit: no sourceSize, so the provider sends every pixel.
            Image {
                id: picture

                anchors {
                    fill: parent
                    margins: 18
                }
                visible: root.hasPicture
                fillMode: Image.PreserveAspectFit
                source: Tracer.frame > 0 ? "image://rattle/render?" + Tracer.frame : ""
                cache: false
                smooth: true
            }

            // Embree's render of the same scene, over the left of ours, up to the divider.
            Item {
                id: reference

                // Shown once Embree's picture is loaded, so it never shows empty or at 0 x 0.
                visible: root.compare && root.hasPicture && embree.status === Image.Ready
                x: picture.x + (picture.width - picture.paintedWidth) / 2
                y: picture.y + (picture.height - picture.paintedHeight) / 2
                width: picture.paintedWidth * divider.fraction
                height: picture.paintedHeight
                clip: true

                // Embree's pictures are 1280 x 720. Loaded at the size ours is rendered at, when
                // that is smaller, both end with as many pixels and are scaled up alike. Larger,
                // it stays 720p.
                Image {
                    id: embree

                    width: picture.paintedWidth
                    height: picture.paintedHeight
                    fillMode: Image.Stretch
                    sourceSize: root.shownSize
                    source: root.shownScene ? root.examples + root.shownScene + "-embree.jpg" : ""
                    asynchronous: true
                    smooth: true
                }
            }

            // layout: may overlap the pictures, whose border it is
            Item {
                id: divider

                property real fraction: 0.5

                visible: reference.visible
                x: reference.x + reference.width - width / 2
                y: reference.y
                width: 32
                height: reference.height

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 2
                    height: parent.height
                    color: Theme.text
                }
                // layout: may overlap the line, which it is the handle of
                Rectangle {
                    anchors.centerIn: parent
                    width: 32
                    height: 32
                    radius: 16
                    color: Theme.text

                    Text {
                        anchors.centerIn: parent
                        text: "⇔"
                        color: Theme.background
                        font {
                            pixelSize: 16
                            bold: true
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.SizeHorCursor
                    onPositionChanged: mouse => {
                        const at = divider.x + mouse.x - reference.x;
                        divider.fraction = Math.max(0, Math.min(1, at / picture.paintedWidth));
                    }
                }
            }

            // layout: may overlap the pictures' edge: its outlined text is legible on them and beside them
            Row {
                visible: reference.visible
                anchors {
                    top: parent.top
                    topMargin: 30
                }
                x: reference.x + 12
                width: picture.paintedWidth - 24

                Badge {
                    width: parent.width / 2
                    text: "EMBREE  ·  " + embree.implicitWidth + " × " + embree.implicitHeight
                }
                Badge {
                    width: parent.width / 2
                    horizontalAlignment: Text.AlignRight
                    text: "RATTLE  ·  " + Tracer.imageWidth + " × " + Tracer.imageHeight
                }
            }

            // Before the first render, and before a render's first pass.
            Column {
                anchors.centerIn: parent
                visible: !root.hasPicture
                spacing: 10

                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: Tracer.busy ? "Rendering " + root.sceneTitle(root.pendingScene)
                          : root.started ? Tracer.status : "No picture yet"
                    color: Theme.text
                    font {
                        pixelSize: 22
                        weight: Font.DemiBold
                    }
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: Tracer.busy ? "Its first pass shows in a moment" : "Pick a scene and press Render"
                    color: Theme.textDim
                    font.pixelSize: 14
                }
            }

            // Where the render is.
            // layout: may overlap the picture's edge: it has a background of its own
            Rectangle {
                visible: root.hasPicture || Tracer.busy
                anchors {
                    left: parent.left
                    bottom: parent.bottom
                    margins: 30
                }
                height: 36
                width: chip.implicitWidth + 28
                radius: 18
                color: "#cc0a0e1a"
                border.color: Tracer.busy ? Theme.amber : Theme.cardBorder

                Text {
                    id: chip

                    anchors.centerIn: parent
                    // While later passes render, the picture shown is an earlier, smaller one.
                    // Its time is the latest render's, so an older picture shows without one.
                    text: !root.hasPicture ? Tracer.status
                          : !root.latestPicture ? Tracer.status + "  ·  previous picture  ·  " + Tracer.imageWidth + " × " + Tracer.imageHeight
                          : Tracer.status + "  ·  " + (Tracer.busy ? "preview " : "")
                            + Tracer.imageWidth + " × " + Tracer.imageHeight + "  ·  " + root.format(Tracer.seconds)
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 13
                }
            }

            // How many of the passes are done.
            Item {
                visible: Tracer.busy
                anchors {
                    left: parent.left
                    right: parent.right
                    bottom: parent.bottom
                    margins: 1
                }
                height: 4

                Rectangle {
                    height: parent.height
                    radius: 2
                    width: parent.width * Tracer.pass / Tracer.passes
                    color: Theme.amber

                    Behavior on width { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
                }
            }
        }

        // ---- The side panel ----
        ColumnLayout {
            spacing: 14
            Layout.preferredWidth: 400
            Layout.maximumWidth: 400
            Layout.fillHeight: true

            Masthead {
                title: "Verified Ray Tracer"
                blurb: "The ray tracer from Rattle's examples, proved against the rendering equation, runs on its own threads. Qt Quick shows each pass as it lands."
                Layout.fillWidth: true
            }

            SectionLabel {
                text: "Scene"
            }
            GridLayout {
                columns: 3
                rowSpacing: 10
                columnSpacing: 10
                Layout.fillWidth: true

                Repeater {
                    model: root.scenes

                    SceneTile {
                        required property var modelData

                        text: modelData[0]
                        picture: root.examples + modelData[1] + "-fast.jpg"
                        checked: root.scene === modelData[1]
                        Layout.fillWidth: true
                        Layout.preferredHeight: 86
                        onClicked: root.scene = modelData[1]
                    }
                }
            }

            SectionLabel {
                text: "Renderer"
            }
            Segmented {
                options: [["Fast · SIMD, tree, threads", "fast"], ["Plain · the spec", "plain"]]
                value: root.renderer
                onPicked: choice => root.renderer = choice
            }

            SectionLabel {
                text: "Size"
            }
            Segmented {
                // 720p is the size of Embree's pictures, which the comparison shows.
                options: [["270p", "480x270"], ["540p", "960x540"], ["720p", "1280x720"], ["1080p", "1920x1080"]]
                value: root.size
                accent: Theme.sky
                onPicked: choice => root.size = choice
            }

            RowLayout {
                spacing: 10
                Layout.fillWidth: true
                Layout.topMargin: 6

                PillButton {
                    text: Tracer.busy ? "Render again" : "Render"
                    primary: true
                    Layout.fillWidth: true
                    onClicked: root.render()
                }
                PillButton {
                    text: "Cancel"
                    visible: Tracer.busy
                    onClicked: Tracer.cancel()
                }
                PillButton {
                    text: "Compare with Embree"
                    checked: root.compare
                    accent: Theme.violet
                    onClicked: root.compare = !root.compare
                }
            }

            SectionLabel {
                text: "Renders"
                Layout.topMargin: 6
            }
            Card {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    anchors {
                        fill: parent
                        margins: 8
                    }
                    model: renders
                    spacing: 2
                    clip: true

                    delegate: Item {
                        id: entry

                        required property string scene
                        required property string renderer
                        required property int wide
                        required property int high
                        required property real seconds

                        width: ListView.view.width
                        height: 40

                        Row {
                            anchors.verticalCenter: parent.verticalCenter
                            x: 10
                            spacing: 10

                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 8
                                height: 8
                                radius: 4
                                color: entry.renderer === "fast" ? Theme.mint : Theme.violet
                            }
                            Text {
                                width: 150
                                text: root.sceneTitle(entry.scene) + " · " + entry.renderer
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: Theme.text
                                font.pixelSize: 13
                            }
                            Text {
                                width: 100
                                text: entry.wide + " × " + entry.high
                                textFormat: Text.PlainText
                                color: Theme.textDim
                                font.pixelSize: 13
                            }
                        }
                        Text {
                            anchors {
                                right: parent.right
                                rightMargin: 12
                                verticalCenter: parent.verticalCenter
                            }
                            text: root.format(entry.seconds)
                            textFormat: Text.PlainText
                            color: Theme.text
                            font {
                                pixelSize: 13
                                weight: Font.DemiBold
                            }
                        }
                    }
                }

                Text {
                    anchors.centerIn: parent
                    visible: renders.count === 0
                    text: "Finished renders and their times show here"
                    color: Theme.textFaint
                    font.pixelSize: 13
                }
            }
        }
    }
}
