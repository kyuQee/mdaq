import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    ColumnLayout {
        anchors.fill: parent; spacing: 10
        RowLayout {
            spacing: 10
            Repeater {
                model: ["Active DAQs", "Total packets", "Aggregate rate", "Seq / Csum errors"]
                delegate: Panel {
                    Layout.fillWidth: true; Layout.preferredHeight: Theme.scaled(86); title: modelData
                    Txt {
                        mono: true; size: 22
                        color: (index === 3 && (dashboard.totalSequenceErrors + dashboard.totalChecksumErrors) > 0) ? Theme.bad : Theme.text
                        text: index === 0 ? dashboard.activeDaqCount + " / " + dashboard.maxRegistrySlots
                            : index === 1 ? dashboard.totalPackets
                            : index === 2 ? dashboard.aggregateGrainsPerSec.toFixed(1) + " g/s"
                            : dashboard.totalSequenceErrors + " / " + dashboard.totalChecksumErrors
                    }
                }
            }
        }
        Panel {
            Layout.fillWidth: true; Layout.preferredHeight: Theme.scaled(150)
            title: "Utilization and channel health"
            Column {
                width: parent.width; spacing: 8
                Txt { text: "Registry slots: " + dashboard.activeDaqCount + " of " + dashboard.maxRegistrySlots + " used" }
                Rectangle {
                    width: parent.width; height: 12; color: Theme.raised
                    Rectangle { height: 12; color: Theme.text; width: parent.width * dashboard.activeDaqCount / Math.max(1, dashboard.maxRegistrySlots) }
                }
                Txt {
                    readonly property int nonHealthyCount: dashboard.unknownChannelCount + dashboard.downChannelCount
                    text: "Channels: " + dashboard.healthyChannelCount + " UP, " + dashboard.unknownChannelCount + " UNK, " + dashboard.downChannelCount + " DOWN ("
                        + (100 * dashboard.healthyChannelCount / Math.max(1, dashboard.healthyChannelCount + nonHealthyCount)).toFixed(1) + "% UP)"
                }
                Rectangle {
                    width: parent.width; height: 12; color: dashboard.activeDaqCount ? Theme.bad : Theme.raised
                    Rectangle { height: 12; color: Theme.ok; width: parent.width * dashboard.healthyChannelCount / Math.max(1, dashboard.healthyChannelCount + dashboard.unknownChannelCount + dashboard.downChannelCount) }
                }
            }
        }
        Panel {
            Layout.fillWidth: true; Layout.fillHeight: true
            title: "DAQ registry"
            component TableLine: Row {
                property var columns: []
                property color tone: Theme.text
                property real rowWidth: 100
                Repeater {
                    model: 9
                    delegate: Txt {
                        width: rowWidth * [0.06, 0.15, 0.18, 0.08, 0.07, 0.07, 0.12, 0.13, 0.14][index]
                        mono: true; elide: Text.ElideRight
                        text: columns[index] === undefined ? "" : columns[index]
                        color: index === 4 ? Theme.ok : index === 5 ? Theme.bad : tone
                    }
                }
            }
            TableLine { id: tableHeader; rowWidth: parent.width; tone: Theme.dim; columns: ["DAQ", "IP address", "MAC address", "Ch", "UP", "DOWN", "Grains/s", "Seq/Csum", "Packets"] }
            Rectangle { y: tableHeader.height + 6; width: parent.width; height: 1; color: Theme.edge }
            ListView {
                anchors.fill: parent; anchors.topMargin: tableHeader.height + 14; clip: true; spacing: 10
                model: dashboard.daqModel
                delegate: TableLine {
                    rowWidth: ListView.view.width
                    columns: [model.slotId, model.ipAddress, model.macAddress, model.channelCount, model.healthyChannelCount, model.downChannelCount, model.grainsPerSecond.toFixed(0), model.sequenceErrors + "/" + model.checksumErrors, model.packetsReceived]
                }
            }
        }
    }
}
