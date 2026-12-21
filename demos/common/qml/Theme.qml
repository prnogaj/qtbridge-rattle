pragma Singleton
import QtQuick

// Colors and sizes, shared by the demos: `Theme.mint`, `Theme.cardRadius`.
QtObject {
    readonly property color background: "#0a0e1a"
    readonly property color backgroundTop: "#111a33"
    readonly property color card: "#111829"
    readonly property color cardBorder: "#1e2942"
    readonly property color cellEmpty: "#151d33"
    readonly property color text: "#e6eaf2"
    readonly property color textDim: "#8a94ad"
    readonly property color textFaint: "#5b6580"
    readonly property color mint: "#5eead4"
    readonly property color sky: "#60a5fa"
    readonly property color violet: "#a78bfa"
    readonly property color indigo: "#6366f1"
    readonly property color amber: "#fbbf24"
    readonly property color rose: "#fb7185"
    readonly property int radius: 16
    readonly property int cardRadius: 14
}
