pragma Singleton
import QtQuick

QtObject {
    property real scaleFactor: 1.0
    readonly property color background: "#000000"
    readonly property color panel: "#0b0b0b"
    readonly property color raised: "#161616"
    readonly property color edge: "#303030"
    readonly property color text: "#f0f0f0"
    readonly property color dim: "#9a9a9a"
    readonly property color ok: "#35c46a"
    readonly property color warn: "#d99b26"
    readonly property color bad: "#e5484d"
    readonly property string uiFont: Qt.fontFamilies().indexOf("Inter") >= 0 ? "Inter" : Qt.application.font.family
    readonly property string monoFont: Qt.fontFamilies().indexOf("JetBrains Mono") >= 0 ? "JetBrains Mono" : "monospace"
    function scaled(pixels) { return Math.round(pixels * scaleFactor) }
}
