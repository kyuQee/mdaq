import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    ColumnLayout {
        anchors.fill: parent; spacing: 10
        Panel {
            Layout.fillWidth: true; Layout.preferredHeight: Theme.scaled(150)
            title: "FPGA Command Center (Host → FPGA UDP opcodes)"
            GridLayout {
                anchors.fill: parent; columns: 3
                Btn {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    text: "Check All DAQs (Top+Bot+Flush)"; glyph: "send"
                    onClicked: dashboard.checkAllDaqs()
                }
                Btn {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    text: "Flush All DAQs (0x00)"; glyph: "terminal"
                    onClicked: dashboard.flushAllDaqs()
                }
                Btn {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    text: "Check Selected DAQ"; glyph: "grid"
                    enabled: dashboard.selectedSlotId > 0
                    onClicked: dashboard.sendFullStatusCheck(dashboard.selectedSlotId)
                }
                Btn {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    text: "Flush Selected DAQ"; glyph: "play"
                    enabled: dashboard.selectedSlotId > 0
                    onClicked: dashboard.sendFlush(dashboard.selectedSlotId)
                }
                Btn {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    text: "Clear DAQ Registry"; glyph: "refresh"
                    onClicked: dashboard.clearRegistry()
                }
                Btn {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    text: "Clear Console"; glyph: "stop"
                    onClicked: dashboard.clearCommandLog()
                }
            }
        }
        Panel {
            Layout.fillWidth: true; Layout.fillHeight: true
            title: "Console (newest first)"
            ListView {
                anchors.fill: parent; clip: true; spacing: 3
                model: dashboard.commandLog
                delegate: Txt { width: ListView.view.width; wrapMode: Text.Wrap; mono: true; text: modelData }
            }
        }
    }
}
