import QtQuick

Canvas {
    property string name: ""
    property color color: Theme.text
    readonly property var svgPaths: ({
        grid: "M3 3h8v8H3z M13 3h8v8h-8z M3 13h8v8H3z M13 13h8v8h-8z",
        chart: "M3.5 18.5l6-6 4 4L22 6.9l-1.4-1.4-7.1 8-4-4L2 17z",
        terminal: "M3 5l7 7-7 7-1.5-1.5L7 12 1.5 6.5z M11 17h11v2H11z",
        stream: "M3 6h18v2H3z M3 11h14v2H3z M3 16h18v2H3z",
        overview: "M5 9h3v10H5z M10.6 5h2.8v14h-2.8z M16.2 13H19v6h-2.8z",
        play: "M8 5v14l11-7z", stop: "M6 6h12v12H6z",
        send: "M2 21L23 12 2 3v7l15 2-15 2z",
        prev: "M15.4 7.4L14 6l-6 6 6 6 1.4-1.4L10.8 12z",
        next: "M10 6L8.6 7.4 13.2 12l-4.6 4.6L10 18l6-6z",
        refresh: "M17.6 6.4C16.2 4.9 14.2 4 12 4c-4.4 0-8 3.6-8 8s3.6 8 8 8c3.7 0 6.8-2.5 7.7-6h-2.1c-.8 2.3-3 4-5.6 4-3.3 0-6-2.700-6-6s2.700-6 6-6c1.7 0 3.1.7 4.2 1.8L13 11h7V4z",
        settings: "M19.14 12.94c.04-.31.06-.63.06-.94s-.02-.63-.06-.94l2.03-1.58a.5.5 0 0 0 .12-.64l-1.92-3.32a.5.5 0 0 0-.61-.22l-2.39.96a7.03 7.03 0 0 0-1.63-.94l-.36-2.54a.5.5 0 0 0-.5-.42h-3.84a.5.5 0 0 0-.5.42l-.36 2.54c-.58.23-1.13.54-1.63.94l-2.39-.96a.5.5 0 0 0-.61.22L2.71 8.84a.5.5 0 0 0 .12.64l2.03 1.58c-.04.31-.06.63-.06.94s.02.63.06.94l-2.03 1.58a.5.5 0 0 0-.12.64l1.92 3.32a.5.5 0 0 0 .61.22l2.39-.96c.5.4 1.05.71 1.63.94l.36 2.54a.5.5 0 0 0 .5.42h3.84a.5.5 0 0 0 .5-.42l.36-2.54c.58-.23 1.13-.54 1.63-.94l2.39.96a.5.5 0 0 0 .61-.22l1.92-3.32a.5.5 0 0 0-.12-.64l-2.03-1.58zM12 15.5A3.5 3.5 0 1 1 12 8.5a3.5 3.5 0 0 1 0 7z"
    })
    width: name === "" ? 0 : Theme.scaled(18); height: width
    onNameChanged: requestPaint()
    onColorChanged: requestPaint()
    onWidthChanged: requestPaint()
    onPaint: {
        var context = getContext("2d")
        context.reset()
        context.scale(width / 24, height / 24)
        context.fillStyle = color
        context.path = svgPaths[name] || ""
        context.fill()
    }
}
