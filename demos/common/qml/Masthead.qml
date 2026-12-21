import QtQuick

// The top of a demo's side panel: what runs it, its title, and a line about it.
Column {
    id: root

    property string title
    property string blurb

    spacing: 6

    Text {
        text: "RATTLE  ×  QT QUICK"
        color: Theme.mint
        font {
            pixelSize: 12
            letterSpacing: 2.5
            weight: Font.Bold
        }
    }
    Text {
        text: root.title
        color: Theme.text
        font {
            pixelSize: 32
            weight: Font.DemiBold
        }
    }
    Text {
        width: root.width
        text: root.blurb
        wrapMode: Text.WordWrap
        lineHeight: 1.25
        color: Theme.textDim
        font.pixelSize: 14
    }
}
