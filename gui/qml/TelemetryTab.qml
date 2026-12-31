import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import mdaq 1.0

Item {
    id: root
    readonly property bool hasSelection: dashboard.selectedSlotId > 0 && dashboard.selectedChannelNumber >= 0

    Component.onCompleted: dashboard.bindPlots(counterPlot, efficiencyPlot, metricPlot)

    ColumnLayout {
        anchors.fill: parent; spacing: 10
        Panel {
            id: headerPanel
            Layout.fillWidth: true; Layout.preferredHeight: Theme.scaled(74)
            readonly property bool channelIsUp: dashboard.selectedChannelHealthColor === "green"
            mark: channelIsUp ? Theme.ok : (dashboard.selectedChannelHealthColor === "yellow" ? Theme.warn : Theme.bad)
            RowLayout {
                anchors.fill: parent; spacing: 8
                Column {
                    spacing: 4
                    Txt { mono: true; size: 19; font.bold: true; text: root.hasSelection ? dashboard.selectedDaqAlias + " / Channel " + dashboard.selectedChannelNumber : "No channel selected" }
                    Txt { mono: true; color: Theme.dim; text: "IP " + dashboard.selectedDaqIp + "   MAC " + dashboard.selectedDaqMac }
                }
                Txt {
                    mono: true; size: 22; font.bold: true; leftPadding: 20
                    text: !root.hasSelection ? "" : dashboard.selectedChannelStatusText
                    color: headerPanel.mark
                }
                Item { Layout.fillWidth: true }
                Btn {
                    text: "Window: " + (dashboard.graphWindowSamples >= 8192 ? "All (8k)" : dashboard.graphWindowSamples)
                    onClicked: {
                        if (dashboard.graphWindowSamples >= 8192) dashboard.graphWindowSamples = 2048
                        else if (dashboard.graphWindowSamples >= 2048) dashboard.graphWindowSamples = 512
                        else if (dashboard.graphWindowSamples >= 512) dashboard.graphWindowSamples = 128
                        else dashboard.graphWindowSamples = 8192
                    }
                }
                Btn { glyph: "refresh"; text: "Auto-Scale"; onClicked: dashboard.resetAllPlotZooms() }
                Btn { glyph: "prev"; text: "Prev"; enabled: root.hasSelection; onClicked: dashboard.stepSelectedChannel(-1) }
                Btn { glyph: "next"; text: "Next"; enabled: root.hasSelection; onClicked: dashboard.stepSelectedChannel(1) }
                Btn { text: "Check"; glyph: "send"; enabled: root.hasSelection; onClicked: dashboard.sendChannelCheck(dashboard.selectedSlotId, dashboard.selectedChannelNumber) }
                Btn { text: "Flush"; glyph: "terminal"; enabled: root.hasSelection; onClicked: dashboard.sendFlush(dashboard.selectedSlotId) }
            }
        }

        RowLayout {
            spacing: 10
            Repeater {
                model: ["Latest counter (0x0)", "Efficiency % (0x1)", "Metric u16 (0x1)", "Samples", "Last delta", "Mean delta"]
                delegate: Panel {
                    Layout.fillWidth: true; Layout.preferredHeight: Theme.scaled(70); Layout.preferredWidth: 1; title: modelData
                    Txt {
                        mono: true; size: 18
                        color: dashboard.selectedChannelIsDown ? Theme.dim : Theme.text
                        text: index === 0 ? dashboard.selectedChannelLatestCounter
                            : index === 1 ? dashboard.selectedChannelEfficiency.toFixed(1) + "%"
                            : index === 2 ? dashboard.selectedChannelMetricValue
                            : index === 3 ? dashboard.selectedChannelSampleCount
                            : index === 4 ? dashboard.selectedChannelLastDeltaText
                            : dashboard.selectedChannelMeanDeltaText
                    }
                }
            }
        }

        Panel {
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 5
            title: "Channel Counter (DTYPE 0x0, 48-bit) — hover for readout, wheel to zoom, drag to pan, double-click to reset"
            ScientificPlot {
                id: counterPlot
                anchors.fill: parent
                lineColor: Theme.text
                integerValues: true
            }
        }

        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 4; spacing: 10

            Panel {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 1
                title: "Efficiency % (DTYPE 0x1, float32)"
                ScientificPlot {
                    id: efficiencyPlot
                    anchors.fill: parent
                    lineColor: Theme.ok
                    unitSuffix: "%"
                    integerValues: false
                }
            }

            Panel {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 1
                title: "Metric Value (DTYPE 0x1, uint16)"
                ScientificPlot {
                    id: metricPlot
                    anchors.fill: parent
                    lineColor: "#58a6ff"
                    integerValues: true
                }
            }
        }
    }
}
