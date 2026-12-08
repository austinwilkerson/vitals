import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root

    required property int baseFontSize
    required property string monoFamily
    required property var fmtFn
    required property var fmtGiBFn
    required property var sensorMeasuredFn
    required property var sensorTextFn

    component FocusPill: Button {
        id: fp
        property bool active: false
        focusPolicy: Qt.NoFocus
        Material.roundedScale: theme.radius
        implicitHeight: 28
        leftPadding: 10
        rightPadding: 10
        background: Rectangle {
            radius: Math.min(5, theme.radius)
            color: fp.active ? theme.accent : (fp.hovered ? theme.colors.selection : theme.cardBackground)
            border.color: fp.active ? theme.accent : theme.bezelBorder
            border.width: 1
        }
        contentItem: Label {
            text: fp.text
            font.pixelSize: Math.max(10, root.baseFontSize - 1)
            font.bold: fp.active
            color: fp.active ? theme.accentForeground : theme.foreground
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        // Top Switcher Bar
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            FocusPill {
                objectName: "focusBackButton"
                text: qsTr("Back to Grid (Esc)")
                onClicked: backend.exitFocus()
            }

            Item { Layout.preferredWidth: 8 }

            FocusPill { text: qsTr("CPU"); active: backend.focusedCard === "cpu"; onClicked: backend.setFocusedCard("cpu") }
            FocusPill { text: qsTr("GPU"); active: backend.focusedCard === "gpu"; onClicked: backend.setFocusedCard("gpu") }
            FocusPill { text: qsTr("Memory"); active: backend.focusedCard === "memory"; onClicked: backend.setFocusedCard("memory") }
            FocusPill { text: qsTr("Disk"); active: backend.focusedCard === "disk"; onClicked: backend.setFocusedCard("disk") }
            FocusPill { text: qsTr("Network"); active: backend.focusedCard === "network"; onClicked: backend.setFocusedCard("network") }
            FocusPill { text: qsTr("Power"); active: backend.focusedCard === "power"; onClicked: backend.setFocusedCard("power") }

            Item { Layout.fillWidth: true }
        }

        // Expanded Graph Card
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 160
            color: theme.cardBackground
            border.color: theme.bezelBorder
            border.width: theme.isRetroPreset ? 2 : 1
            radius: theme.radius

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: backend.focusedCard === "cpu" ? (backend.currentSample.cpuModel || qsTr("CPU Focus"))
                              : backend.focusedCard === "gpu" ? (backend.currentSample.gpuName || qsTr("GPU Focus"))
                              : backend.focusedCard === "memory" ? qsTr("Memory & zRAM Focus")
                              : backend.focusedCard === "disk" ? qsTr("Disk I/O Focus")
                              : backend.focusedCard === "network" ? qsTr("Network Focus")
                              : qsTr("Power & Thermals Focus")
                        font.bold: true
                        font.pixelSize: root.baseFontSize + 2
                        elide: Text.ElideRight
                    }
                    Label {
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize
                        color: theme.accent
                        text: backend.focusedCard === "cpu" ? root.sensorTextFn(backend.currentSample.cpuTotal, "%", 1)
                              : backend.focusedCard === "gpu" ? root.sensorTextFn(backend.currentSample.gpuUtil, "%", 0)
                              : backend.focusedCard === "memory" && root.sensorMeasuredFn(backend.currentSample.ramTotalMb)
                                ? root.fmtGiBFn(backend.currentSample.ramUsedMb.value) + " / " + root.fmtGiBFn(backend.currentSample.ramTotalMb.value)
                              : backend.focusedCard === "disk" ? root.sensorTextFn(backend.currentSample.diskReadMbps, " MB/s", 1)
                              : backend.focusedCard === "network" ? root.sensorTextFn(backend.currentSample.netRxMbps, " Mbps", 2)
                              : root.sensorTextFn(backend.currentSample.cpuTempC, " °C", 0)
                    }
                }

                MeterGraph {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    LayoutMirroring.enabled: false
                    series: backend.timelineSeries
                    metricKey: backend.focusedCard === "cpu" ? "cpu"
                               : backend.focusedCard === "gpu" ? "gpu"
                               : backend.focusedCard === "memory" ? "mem"
                               : backend.focusedCard === "disk" ? "diskRead"
                               : backend.focusedCard === "network" ? "netRx"
                               : "power"
                    secondaryKey: backend.focusedCard === "disk" ? "diskWrite"
                                  : backend.focusedCard === "network" ? "netTx" : ""
                    autoScale: backend.focusedCard === "disk" || backend.focusedCard === "network" || backend.focusedCard === "power"
                    traceColor: backend.focusedCard === "gpu" ? theme.colors.cyan
                                : backend.focusedCard === "memory" ? theme.colors.green
                                : backend.focusedCard === "disk" ? theme.colors.orange
                                : backend.focusedCard === "network" ? theme.colors.blue
                                : backend.focusedCard === "power" ? theme.colors.yellow
                                : theme.accent
                    scrubIndex: backend.scrubIndex
                    interactiveScrub: true
                    maxPoints: 180
                    onClickedIndex: function(idx) { backend.scrubTo(idx) }
                }
            }
        }

        // Deep Subsystem Inspector Body
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: theme.cardBackground
            border.color: theme.bezelBorder
            border.width: 1
            radius: theme.radius

            // 1. CPU Focus Body
            ColumnLayout {
                visible: backend.focusedCard === "cpu"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Label {
                        text: qsTr("Load %1 · %2 · %3")
                            .arg(root.fmtFn(backend.currentSample.load1 || 0, 2))
                            .arg(root.fmtFn(backend.currentSample.load5 || 0, 2))
                            .arg(root.fmtFn(backend.currentSample.load15 || 0, 2))
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize - 1
                    }
                    Label {
                        text: qsTr("Governor: %1").arg(backend.currentSample.cpuGovernor || qsTr("n/a"))
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize - 1
                        color: theme.colors.dark_foreground || theme.foreground
                    }
                    Label {
                        text: qsTr("Ctx/s %1 · IRQ/s %2")
                            .arg(root.fmtFn(backend.currentSample.ctxSwitchesPerSec || 0, 0))
                            .arg(root.fmtFn(backend.currentSample.interruptsPerSec || 0, 0))
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize - 1
                        color: theme.colors.dark_foreground || theme.foreground
                    }
                    Item { Layout.fillWidth: true }
                }

                GridView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    cellWidth: Math.max(125, Math.floor(width / Math.max(2, Math.min(8, Math.floor(width / 130)))))
                    cellHeight: 42
                    model: backend.currentSample.cores || []
                    delegate: Item {
                        required property var modelData
                        width: GridView.view.cellWidth
                        height: GridView.view.cellHeight
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 3
                            radius: Math.min(4, theme.radius)
                            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                            border.color: theme.bezelBorder
                            border.width: 1

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 5
                                spacing: 2
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        text: (modelData.coreType === "P" ? "P" : modelData.coreType === "E" ? "E" : "C") + modelData.id
                                        font.family: root.monoFamily
                                        font.pixelSize: Math.max(9, root.baseFontSize - 2)
                                        font.bold: true
                                        color: modelData.coreType === "P" ? theme.accent : theme.foreground
                                    }
                                    Item { Layout.fillWidth: true }
                                    Label {
                                        text: root.fmtFn(modelData.usagePct || 0, 0) + "%"
                                        font.family: root.monoFamily
                                        font.pixelSize: Math.max(9, root.baseFontSize - 2)
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 5
                                    radius: 2
                                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
                                    Rectangle {
                                        width: parent.width * Math.max(0, Math.min(1, (modelData.usagePct || 0) / 100.0))
                                        height: parent.height
                                        radius: 2
                                        color: (modelData.usagePct || 0) > 85 ? theme.colors.red : theme.accent
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // 2. GPU Focus Body
            ColumnLayout {
                visible: backend.focusedCard === "gpu"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Label {
                        text: qsTr("PCIe: %1").arg(backend.currentSample.gpuPcieLink || qsTr("n/a"))
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize - 1
                    }
                    Label {
                        text: root.sensorMeasuredFn(backend.currentSample.gpuGttTotalMb)
                              ? qsTr("GTT %1 / %2")
                                .arg(root.fmtGiBFn(backend.currentSample.gpuGttUsedMb.value))
                                .arg(root.fmtGiBFn(backend.currentSample.gpuGttTotalMb.value))
                              : qsTr("GTT n/a")
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize - 1
                    }
                    Label {
                        text: qsTr("Power %1 · Cap %2")
                            .arg(root.sensorTextFn(backend.currentSample.gpuPowerW, " W", 1))
                            .arg(root.sensorTextFn(backend.currentSample.gpuPowerCapW, " W", 0))
                        font.family: root.monoFamily
                        font.pixelSize: root.baseFontSize - 1
                    }
                    Item { Layout.fillWidth: true }
                }

                Label {
                    text: qsTr("Per-Process GPU Attribution (DRM fdinfo)")
                    font.bold: true
                    color: theme.colors.dark_foreground || theme.foreground
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: backend.currentSample.gpuClients || []
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 34
                        radius: Math.min(4, theme.radius)
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            Label {
                                Layout.fillWidth: true
                                text: (modelData.name || "") + " (PID " + (modelData.pid || 0) + ")"
                                font.family: root.monoFamily
                                elide: Text.ElideRight
                            }
                            Label {
                                text: qsTr("VRAM %1 MiB · GTT %2 MiB")
                                    .arg(root.fmtFn(modelData.vramMb || 0, 1))
                                    .arg(root.fmtFn(modelData.gttMb || 0, 1))
                                font.family: root.monoFamily
                                color: theme.colors.cyan
                            }
                        }
                    }
                }

                Label {
                    visible: !(backend.currentSample.gpuClients && backend.currentSample.gpuClients.length > 0)
                    text: qsTr("No active user DRM GPU clients detected")
                    color: theme.colors.dark_foreground || theme.foreground
                }
            }

            // 3. Memory Focus Body
            ColumnLayout {
                visible: backend.focusedCard === "memory"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                Label {
                    text: qsTr("Memory Breakdown (Anon · Cache · Slab · Buffers · Dirty)")
                    font.bold: true
                    color: theme.colors.dark_foreground || theme.foreground
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: 14
                    rowSpacing: 6
                    Label { text: qsTr("Active Anon: %1").arg(root.fmtGiBFn(backend.currentSample.memActiveAnonMb || 0)); font.family: root.monoFamily }
                    Label { text: qsTr("File Cache: %1").arg(root.fmtGiBFn(backend.currentSample.memFileCacheMb || 0)); font.family: root.monoFamily }
                    Label { text: qsTr("Kernel Slab: %1").arg(root.fmtGiBFn(backend.currentSample.memSlabMb || 0)); font.family: root.monoFamily }
                    Label { text: qsTr("Buffers: %1").arg(root.fmtFn(backend.currentSample.memBuffersMb || 0, 0) + " MiB"); font.family: root.monoFamily }
                    Label { text: qsTr("Dirty: %1").arg(root.fmtFn(backend.currentSample.memDirtyMb || 0, 1) + " MiB"); font.family: root.monoFamily }
                    Label { text: qsTr("Writeback: %1").arg(root.fmtFn(backend.currentSample.memWritebackMb || 0, 1) + " MiB"); font.family: root.monoFamily }
                }

                Label {
                    Layout.fillWidth: true
                    text: qsTr("SMBIOS Spec: %1").arg(backend.currentSample.ramSpecText || (backend.currentSample.ramSpec ? backend.currentSample.ramSpec.detail : qsTr("Unavailable")))
                    font.family: root.monoFamily
                    color: theme.colors.green
                    elide: Text.ElideRight
                }
                Item { Layout.fillHeight: true }
            }

            // 4. Disk Focus Body
            ColumnLayout {
                visible: backend.focusedCard === "disk"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                Label {
                    text: qsTr("Block Devices & Active I/O Schedulers")
                    font.bold: true
                    color: theme.colors.dark_foreground || theme.foreground
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: backend.currentSample.disks || []
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 36
                        radius: Math.min(4, theme.radius)
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            Label { Layout.preferredWidth: 110; text: modelData.name || ""; font.bold: true; font.family: root.monoFamily }
                            Label { Layout.preferredWidth: 100; text: modelData.scheduler || "-"; font.family: root.monoFamily; color: theme.colors.dark_foreground || theme.foreground }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("R %1 · W %2 MB/s · %3 IOPS")
                                    .arg(root.fmtFn(modelData.readMbps || 0, 1))
                                    .arg(root.fmtFn(modelData.writeMbps || 0, 1))
                                    .arg(root.fmtFn(modelData.iops || 0, 0))
                                font.family: root.monoFamily
                            }
                            Label {
                                text: root.fmtFn(modelData.busyPct || 0, 0) + "%"
                                font.family: root.monoFamily
                                color: theme.colors.orange
                            }
                        }
                    }
                }
            }

            // 5. Network Focus Body
            ColumnLayout {
                visible: backend.focusedCard === "network"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                Label {
                    text: qsTr("Network Interfaces")
                    font.bold: true
                    color: theme.colors.dark_foreground || theme.foreground
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: backend.currentSample.netInterfaces || []
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 36
                        radius: Math.min(4, theme.radius)
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            Label { Layout.preferredWidth: 120; text: modelData.name || ""; font.bold: true; font.family: root.monoFamily }
                            Label { Layout.preferredWidth: 90; text: modelData.operstate || "-"; font.family: root.monoFamily; color: theme.colors.dark_foreground || theme.foreground }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("RX %1 Mbps · TX %2 Mbps")
                                    .arg(root.fmtFn(modelData.rxMbps || 0, 2))
                                    .arg(root.fmtFn(modelData.txMbps || 0, 2))
                                font.family: root.monoFamily
                            }
                            Label {
                                text: qsTr("Drops %1 · Errors %2").arg(modelData.drops || 0).arg(modelData.errors || 0)
                                font.family: root.monoFamily
                                color: theme.colors.blue
                            }
                        }
                    }
                }
            }

            // 6. Power & Thermals Focus Body
            ColumnLayout {
                visible: backend.focusedCard === "power"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Label {
                        visible: root.sensorMeasuredFn(backend.currentSample.batteryHealthPct)
                        text: qsTr("Battery Health %1% · Cycles %2")
                            .arg(root.fmtFn(backend.currentSample.batteryHealthPct ? backend.currentSample.batteryHealthPct.value : 0, 1))
                            .arg(backend.currentSample.batteryCycles >= 0 ? backend.currentSample.batteryCycles : 0)
                        font.family: root.monoFamily
                        color: theme.colors.green
                    }
                    Item { Layout.fillWidth: true }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Label { text: qsTr("All Thermal Sensors (hwmon)"); font.bold: true; color: theme.colors.dark_foreground || theme.foreground }
                        ListView {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 3
                            model: backend.currentSample.thermals || []
                            delegate: RowLayout {
                                required property var modelData
                                width: ListView.view.width
                                height: 24
                                Label { Layout.fillWidth: true; text: modelData.source + " · " + modelData.label; font.family: root.monoFamily; elide: Text.ElideRight }
                                Label { text: root.fmtFn(modelData.tempC || 0, 1) + " °C"; font.family: root.monoFamily; color: (modelData.tempC || 0) >= 85 ? theme.colors.red : theme.foreground }
                            }
                        }
                    }

                    ColumnLayout {
                        Layout.preferredWidth: 260
                        Layout.fillHeight: true
                        Label { text: qsTr("Fans"); font.bold: true; color: theme.colors.dark_foreground || theme.foreground }
                        ListView {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 3
                            model: backend.currentSample.fans || []
                            delegate: RowLayout {
                                required property var modelData
                                width: ListView.view.width
                                height: 24
                                Label { Layout.fillWidth: true; text: modelData.source + " · " + modelData.label; font.family: root.monoFamily; elide: Text.ElideRight }
                                Label { text: root.fmtFn(modelData.rpm || 0, 0) + " RPM"; font.family: root.monoFamily; color: theme.colors.yellow }
                            }
                        }
                    }
                }
            }
        }
    }
}
