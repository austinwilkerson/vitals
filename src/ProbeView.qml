import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root

    required property int baseFontSize
    required property string monoFamily
    required property var fmtFn

    component ProbeCard: Rectangle {
        id: pc
        property string probeId: ""
        property string title: ""
        property string subtitle: ""
        Layout.fillWidth: true
        Layout.preferredHeight: 112
        color: theme.cardBackground
        border.color: backend.activeProbeId === pc.probeId ? theme.accent : theme.bezelBorder
        border.width: backend.activeProbeId === pc.probeId ? 2 : 1
        radius: theme.radius

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 6
            Label { text: pc.title; font.bold: true; font.pixelSize: root.baseFontSize + 1 }
            Label {
                Layout.fillWidth: true
                text: pc.subtitle
                font.pixelSize: Math.max(10, root.baseFontSize - 2)
                color: theme.colors.dark_foreground || theme.foreground
                wrapMode: Text.Wrap
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    id: runBtn
                    enabled: !backend.probeRunning || backend.activeProbeId === pc.probeId
                    text: backend.activeProbeId === pc.probeId ? qsTr("Cancel") : qsTr("Run Probe")
                    highlighted: backend.activeProbeId !== pc.probeId
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    implicitHeight: 30
                    onClicked: backend.activeProbeId === pc.probeId ? backend.cancelProbe() : backend.runProbe(pc.probeId)
                    contentItem: Label {
                        text: runBtn.text
                        font.pixelSize: Math.max(10, root.baseFontSize - 1)
                        font.bold: true
                        color: runBtn.highlighted ? theme.accentForeground : theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        Label {
            Layout.fillWidth: true
            text: qsTr("Short sanity probes run off the UI thread while the Black Box records live thermals and power.")
            color: theme.colors.dark_foreground || theme.foreground
            wrapMode: Text.Wrap
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            rowSpacing: 10
            columnSpacing: 10

            ProbeCard {
                probeId: "cpu"
                title: qsTr("CPU Multi-Core Sanity")
                subtitle: qsTr("2s all-core compute burst to verify boost clocks and thermal climb")
            }
            ProbeCard {
                probeId: "memory"
                title: qsTr("Memory Bandwidth")
                subtitle: qsTr("64 MiB streaming copy throughput test")
            }
            ProbeCard {
                probeId: "disk"
                title: qsTr("Disk Sequential I/O")
                subtitle: qsTr("64 MiB auto-cleaned temp file write/read throughput test")
            }
            ProbeCard {
                probeId: "gpu"
                title: qsTr("GPU Telemetry Sanity")
                subtitle: qsTr("Captures active DRM clock, temperature, and VRAM state")
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: theme.cardBackground
            border.color: theme.bezelBorder
            border.width: 1
            radius: theme.radius

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                Label {
                    text: qsTr("Probe Run History")
                    font.bold: true
                    color: theme.colors.dark_foreground || theme.foreground
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: backend.probeResults
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 44
                        radius: Math.min(4, theme.radius)
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            spacing: 10
                            Label { Layout.preferredWidth: 70; text: modelData.timestampText; font.family: root.monoFamily; color: theme.colors.dark_foreground || theme.foreground }
                            Label { Layout.preferredWidth: 170; text: modelData.name; font.bold: true; elide: Text.ElideRight }
                            Label { Layout.fillWidth: true; text: modelData.detail; font.family: root.monoFamily; color: theme.colors.dark_foreground || theme.foreground; elide: Text.ElideRight }
                            Label {
                                visible: modelData.peakTempC >= 0
                                text: root.fmtFn(modelData.startTempC || 0, 0) + "→" + root.fmtFn(modelData.peakTempC || 0, 0) + " °C"
                                font.family: root.monoFamily
                                color: theme.colors.red
                            }
                            Label { text: modelData.scoreText; font.family: root.monoFamily; font.bold: true; color: theme.accent }
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: backend.probeResults.length === 0
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("No probes run yet. Click Run Probe above to capture a baseline.")
                    color: theme.colors.dark_foreground || theme.foreground
                }
            }
        }
    }
}
