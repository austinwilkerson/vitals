import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1080
    height: 740
    minimumWidth: 680
    minimumHeight: 500
    visible: true
    title: "Vitals"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property int baseFontSize: theme.textSize
    readonly property string monoFamily: "monospace"
    property string pendingKillSignal: ""

    readonly property bool typing: searchField.activeFocus || footprintView.searchFocused || helpPopup.opened || settingsPopup.opened

    function fmt(val, dec) {
        void(translator.language)
        if (val === undefined || val === null || isNaN(val))
            return "0"
        return Number(val).toLocaleString(Qt.locale(), "f", dec !== undefined ? dec : 1)
    }

    function fmtGiB(mbVal) {
        void(translator.language)
        return fmt((mbVal || 0) / 1024.0, 1) + " GiB"
    }

    function sensorMeasured(reading) {
        return reading && reading.state === "Measured"
    }

    function sensorText(reading, suffix, dec) {
        void(translator.language)
        if (!reading || reading.state === "Unavailable")
            return qsTr("Unavailable")
        if (reading.state === "Restricted")
            return qsTr("Restricted")
        return fmt(reading.value, dec !== undefined ? dec : 1) + (suffix || "")
    }

    function stateLabel(state) {
        void(translator.language)
        if (state === "Measured") return qsTr("Measured")
        if (state === "Restricted") return qsTr("Restricted")
        if (state === "Unavailable") return qsTr("Unavailable")
        return ""
    }

    function severityColor(sev) {
        if (sev === "critical") return theme.colors.red
        if (sev === "warn") return theme.colors.yellow
        if (sev === "paused") return theme.colors.orange
        if (sev === "replay") return theme.colors.cyan
        return theme.colors.green
    }

    function severityLabel(sev) {
        if (sev === "critical") return qsTr("CRITICAL")
        if (sev === "warn") return qsTr("BOTTLENECK")
        if (sev === "paused") return qsTr("PAUSED")
        if (sev === "replay") return qsTr("REPLAY")
        if (sev === "warming") return qsTr("WARMING")
        return qsTr("HEALTHY")
    }

    function coreTopologyText(sample) {
        void(translator.language)
        if (!sample) return ""
        var phys = sample.physicalCoreCount || 0
        var total = sample.totalCoreCount || 0
        var numa = sample.numaNodeCount || 1
        if (sample.pCoreCount > 0 && sample.eCoreCount > 0)
            return qsTr("%1P + %2E threads · %3 NUMA").arg(sample.pCoreCount).arg(sample.eCoreCount).arg(numa)
        return qsTr("%1C / %2T · %3 NUMA").arg(phys).arg(total).arg(numa)
    }

    function workloadSubtitle(row) {
        void(translator.language)
        if (!row) return ""
        if (row.kind === "app")
            return qsTr("%Ln processes", "", row.processCount || 0)
        if (row.kind === "service")
            return (row.scope === "user" ? qsTr("user") : qsTr("system")) + " · " + (row.activeState || "") + " (" + (row.subState || "") + ")"
        return "PID " + (row.pid || 0) + " · " + (row.user || "")
    }

    function workloadMetric(row) {
        void(translator.language)
        if (!row) return ""
        if (row.kind === "service")
            return row.activeState || ""
        return fmt(row.cpuPct || 0, 1) + "%  ·  " + fmt(row.rssMb || 0, 0) + " MiB"
    }

    component NavPill: Button {
        id: pillBtn
        property bool active: false
        property color activeColor: theme.accent
        focusPolicy: Qt.NoFocus
        Material.roundedScale: theme.radius
        implicitHeight: 32
        leftPadding: 12
        rightPadding: 12
        topPadding: 4
        bottomPadding: 4
        background: Rectangle {
            radius: Math.min(6, theme.radius)
            color: pillBtn.active ? pillBtn.activeColor
                                  : (pillBtn.hovered ? theme.colors.selection : theme.cardBackground)
            border.color: pillBtn.active ? pillBtn.activeColor : theme.bezelBorder
            border.width: 1
        }
        contentItem: Label {
            text: pillBtn.text
            font.pixelSize: win.baseFontSize
            font.bold: pillBtn.active
            color: pillBtn.active ? theme.accentForeground : theme.foreground
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    component TelemetryCard: Rectangle {
        id: card
        property string cardTitle: ""
        property string cardId: ""
        property string badgeText: ""
        property color badgeColor: theme.colors.muted
        property bool badgeActionable: false
        signal badgeClicked()
        default property alias bodyContent: cardBody.data

        Layout.fillWidth: true
        Layout.fillHeight: true
        color: theme.cardBackground
        border.color: (card.cardId !== "" && cardHover.hovered) ? theme.accent : theme.bezelBorder
        border.width: (theme.isRetroPreset || (card.cardId !== "" && cardHover.hovered)) ? 2 : 1
        radius: theme.radius

        HoverHandler { id: cardHover }

        MouseArea {
            anchors.fill: parent
            enabled: card.cardId !== ""
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: backend.setFocusedCard(card.cardId)
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 6

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 2
                visible: theme.isRetroPreset
                color: theme.accent
                opacity: 0.75
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: card.cardTitle
                    font.pixelSize: win.baseFontSize
                    font.bold: true
                    color: theme.colors.dark_foreground || theme.foreground
                    elide: Text.ElideRight
                }

                Rectangle {
                    visible: card.badgeText !== ""
                    Layout.preferredHeight: 20
                    Layout.preferredWidth: badgeLbl.implicitWidth + 12
                    radius: Math.min(4, theme.radius)
                    color: Qt.rgba(card.badgeColor.r, card.badgeColor.g, card.badgeColor.b, 0.16)
                    border.color: card.badgeColor
                    border.width: 1

                    Label {
                        id: badgeLbl
                        anchors.centerIn: parent
                        text: card.badgeText
                        font.pixelSize: Math.max(10, win.baseFontSize - 2)
                        font.bold: true
                        color: card.badgeColor
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: card.badgeActionable
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: card.badgeClicked()
                    }
                }
            }

            ColumnLayout {
                id: cardBody
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 4
            }
        }
    }

    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: backend.setWorkspace(0) }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: backend.setWorkspace(1) }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: backend.setWorkspace(2) }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: backend.setWorkspace(3) }
    Shortcut { sequence: "5"; enabled: !win.typing; onActivated: backend.setWorkspace(4) }
    Shortcut { sequence: "Space"; enabled: !win.typing; onActivated: backend.togglePaused() }
    Shortcut { sequence: "Left"; enabled: !win.typing; onActivated: backend.scrubStep(-5) }
    Shortcut { sequence: "Right"; enabled: !win.typing; onActivated: backend.scrubStep(5) }
    Shortcut { sequence: "L"; enabled: !win.typing; onActivated: backend.jumpToLive() }
    Shortcut { sequence: "M"; enabled: !win.typing; onActivated: theme.toggleMeterStyle() }
    Shortcut { sequence: "T"; enabled: !win.typing; onActivated: theme.cycleTheme() }
    Shortcut {
        sequence: "/"
        enabled: !win.typing
        onActivated: {
            backend.setWorkspace(2)
            searchField.forceActiveFocus()
        }
    }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: settingsPopup.opened ? settingsPopup.close() : settingsPopup.open() }
    Shortcut { sequence: "?"; enabled: !searchField.activeFocus; onActivated: helpPopup.opened ? helpPopup.close() : helpPopup.open() }
    Shortcut {
        sequence: "Escape"
        enabled: true
        onActivated: {
            if (helpPopup.opened)
                helpPopup.close()
            else if (settingsPopup.opened)
                settingsPopup.close()
            else if (win.pendingKillSignal !== "")
                win.pendingKillSignal = ""
            else if (searchField.activeFocus)
                searchField.focus = false
            else if (backend.drawerOpen)
                backend.closeDrawer()
            else if (backend.focusedCard !== "")
                backend.exitFocus()
        }
    }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10

            // Top Workspace & Controls Bar
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                NavPill {
                    objectName: "tabVitals"
                    text: qsTr("1 Vitals")
                    active: backend.workspace === 0
                    onClicked: backend.setWorkspace(0)
                }
                NavPill {
                    objectName: "tabBlackBox"
                    text: qsTr("2 Black Box")
                    active: backend.workspace === 1
                    onClicked: backend.setWorkspace(1)
                }
                NavPill {
                    objectName: "tabWorkloads"
                    text: qsTr("3 Workloads")
                    active: backend.workspace === 2
                    onClicked: backend.setWorkspace(2)
                }
                NavPill {
                    objectName: "tabFootprint"
                    text: qsTr("4 Footprint")
                    active: backend.workspace === 3
                    onClicked: backend.setWorkspace(3)
                }
                NavPill {
                    objectName: "tabProbe"
                    text: qsTr("5 Probe")
                    active: backend.workspace === 4
                    onClicked: backend.setWorkspace(4)
                }

                Item { Layout.fillWidth: true }

                // Source Status Pill
                Rectangle {
                    Layout.preferredHeight: 30
                    Layout.preferredWidth: sourceLbl.implicitWidth + 18
                    radius: Math.min(6, theme.radius)
                    color: theme.cardBackground
                    border.color: backend.replayMode ? theme.colors.cyan
                                  : (backend.daemonConnected ? theme.colors.green : theme.bezelBorder)
                    border.width: 1

                    Label {
                        id: sourceLbl
                        anchors.centerIn: parent
                        text: backend.replayMode ? qsTr("REPLAY · %1").arg(backend.replayFileName)
                              : (backend.daemonConnected ? qsTr("vitalsd · 30m") : qsTr("In-App · %1").arg(backend.historyWindowText))
                        font.family: win.monoFamily
                        font.pixelSize: Math.max(10, win.baseFontSize - 1)
                        color: backend.replayMode ? theme.colors.cyan
                               : (backend.daemonConnected ? theme.colors.green : theme.foreground)
                    }
                }

                NavPill {
                    objectName: "pauseButton"
                    text: backend.paused ? qsTr("Resume") : qsTr("Pause")
                    active: backend.paused
                    activeColor: theme.colors.orange
                    onClicked: backend.togglePaused()
                }

                NavPill {
                    objectName: "meterToggleButton"
                    text: theme.segmentedMeters ? qsTr("LED") : qsTr("Smooth")
                    onClicked: theme.toggleMeterStyle()
                }

                NavPill {
                    objectName: "themeButton"
                    text: theme.themeName
                    onClicked: theme.cycleTheme()
                }

                NavPill {
                    objectName: "settingsButton"
                    text: qsTr("Settings")
                    active: settingsPopup.opened
                    onClicked: settingsPopup.open()
                }

                NavPill {
                    objectName: "helpButton"
                    text: "?"
                    active: helpPopup.opened
                    onClicked: helpPopup.open()
                }
            }

            // Optional inline status / error toast
            Rectangle {
                visible: backend.statusBanner !== ""
                Layout.fillWidth: true
                Layout.preferredHeight: 32
                radius: Math.min(6, theme.radius)
                color: backend.statusIsError ? Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.16)
                                             : Qt.rgba(theme.colors.green.r, theme.colors.green.g, theme.colors.green.b, 0.14)
                border.color: backend.statusIsError ? theme.colors.red : theme.colors.green
                border.width: 1

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        text: backend.statusBanner
                        font.pixelSize: win.baseFontSize - 1
                        color: theme.foreground
                        elide: Text.ElideRight
                    }
                    NavPill {
                        text: qsTr("Dismiss")
                        implicitHeight: 24
                        onClicked: backend.clearStatus()
                    }
                }
            }

            // Shared Bottleneck Verdict + Interactive Time-Scrub Strip (Workspaces 1, 2 & 5)
            Rectangle {
                visible: backend.workspace === 0 || backend.workspace === 1 || backend.workspace === 4
                Layout.fillWidth: true
                Layout.preferredHeight: 84
                color: theme.cardBackground
                border.color: theme.bezelBorder
                border.width: theme.isRetroPreset ? 2 : 1
                radius: theme.radius

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Rectangle {
                            Layout.preferredHeight: 22
                            Layout.preferredWidth: sevText.implicitWidth + 14
                            radius: Math.min(4, theme.radius)
                            color: win.severityColor(backend.verdict.severity)

                            Label {
                                id: sevText
                                anchors.centerIn: parent
                                text: win.severityLabel(backend.verdict.severity)
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                font.bold: true
                                color: "#0b0c10"
                            }
                        }

                        Label {
                            objectName: "verdictSummary"
                            Layout.fillWidth: true
                            text: backend.verdict.summary || ""
                            font.pixelSize: win.baseFontSize
                            font.bold: true
                            color: theme.foreground
                            elide: Text.ElideRight
                        }

                        Label {
                            visible: settings.selfMonitorEnabled && win.sensorMeasured(backend.currentSample.selfRssMb)
                            text: qsTr("Self: %1% · %2 MiB")
                                .arg(win.fmt(backend.currentSample.selfCpuPct ? backend.currentSample.selfCpuPct.value : 0, 1))
                                .arg(win.fmt(backend.currentSample.selfRssMb ? backend.currentSample.selfRssMb.value : 0, 0))
                            font.family: win.monoFamily
                            font.pixelSize: Math.max(10, win.baseFontSize - 2)
                            color: theme.colors.dark_foreground || theme.foreground
                        }

                        Label {
                            text: backend.selectedTimestampText + " · " + backend.selectedRelativeText
                            font.family: win.monoFamily
                            font.pixelSize: Math.max(10, win.baseFontSize - 1)
                            color: (backend.scrubIndex >= 0 || backend.paused || backend.replayMode) ? theme.accent : theme.foreground
                        }

                        NavPill {
                            visible: backend.scrubIndex >= 0 || backend.paused || backend.replayMode
                            text: backend.replayMode ? qsTr("Exit Replay") : qsTr("Live")
                            active: true
                            implicitHeight: 24
                            onClicked: backend.jumpToLive()
                        }
                    }

                    // Interactive Time-Scrub Timeline
                    MeterGraph {
                        objectName: "scrubBar"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        LayoutMirroring.enabled: false
                        series: backend.timelineSeries
                        metricKey: "cpu"
                        scrubIndex: backend.scrubIndex
                        interactiveScrub: true
                        maxPoints: -1
                        showGrid: false
                        onClickedIndex: function(idx) { backend.scrubTo(idx) }
                    }
                }
            }

            // Main Workspace Stack
            StackLayout {
                id: workspaceStack
                objectName: "workspaceStack"
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: backend.workspace

                // Workspace 1: Live 6-Card Telemetry Grid or Zoomed Focus View
                Item {
                    GridLayout {
                        visible: backend.focusedCard === ""
                        anchors.fill: parent
                        columns: win.width >= 880 ? 3 : 2
                        rowSpacing: 10
                        columnSpacing: 10

                        // Card 1: CPU
                        TelemetryCard {
                            objectName: "cardCpu"
                            cardId: "cpu"
                            cardTitle: qsTr("CPU")
                            badgeText: backend.currentSample.cpuTotal ? win.stateLabel(backend.currentSample.cpuTotal.state) : ""
                            badgeColor: win.sensorMeasured(backend.currentSample.cpuTotal) ? theme.colors.green : theme.colors.muted

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.sensorText(backend.currentSample.cpuTotal, "%", 1)
                                    font.family: win.monoFamily
                                    font.pixelSize: 26
                                    font.bold: true
                                    color: theme.accent
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.psiCpuSome10)
                                          ? qsTr("PSI %1%").arg(win.fmt(backend.currentSample.psiCpuSome10.value, 1))
                                          : qsTr("PSI n/a")
                                    font.family: win.monoFamily
                                    font.pixelSize: win.baseFontSize - 1
                                    color: theme.colors.dark_foreground || theme.foreground
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Usr %1% · Sys %2% · IO %3%")
                                    .arg(win.fmt(backend.currentSample.cpuUserPct || 0, 1))
                                    .arg(win.fmt(backend.currentSample.cpuSysPct || 0, 1))
                                    .arg(win.fmt(backend.currentSample.cpuIowaitPct || 0, 1))
                                font.family: win.monoFamily
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.foreground
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                text: win.coreTopologyText(backend.currentSample)
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "cpu"
                                traceColor: theme.accent
                                scrubIndex: backend.scrubIndex
                            }
                        }

                        // Card 2: GPU & VRAM
                        TelemetryCard {
                            objectName: "cardGpu"
                            cardId: "gpu"
                            cardTitle: qsTr("GPU & VRAM")
                            badgeText: backend.currentSample.gpuUtil && !win.sensorMeasured(backend.currentSample.gpuUtil)
                                       ? win.stateLabel(backend.currentSample.gpuUtil.state) : ""
                            badgeColor: theme.colors.yellow

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.sensorText(backend.currentSample.gpuUtil, "%", 0)
                                    font.family: win.monoFamily
                                    font.pixelSize: 26
                                    font.bold: true
                                    color: theme.colors.cyan
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.gpuFreqMhz)
                                          ? win.fmt(backend.currentSample.gpuFreqMhz.value, 0) + " MHz"
                                          : ""
                                    font.family: win.monoFamily
                                    font.pixelSize: win.baseFontSize - 1
                                    color: theme.colors.dark_foreground || theme.foreground
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: win.sensorMeasured(backend.currentSample.gpuVramTotalMb)
                                      ? qsTr("VRAM %1 / %2")
                                        .arg(win.fmtGiB(backend.currentSample.gpuVramUsedMb.value))
                                        .arg(win.fmtGiB(backend.currentSample.gpuVramTotalMb.value))
                                      : (backend.currentSample.gpuUtil ? backend.currentSample.gpuUtil.detail : qsTr("No GPU detected"))
                                font.family: win.monoFamily
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.foreground
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                text: (backend.currentSample.gpuName || qsTr("Integrated / Unknown"))
                                      + (win.sensorMeasured(backend.currentSample.gpuTempC)
                                         ? " · " + win.fmt(backend.currentSample.gpuTempC.value, 0) + " °C" : "")
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "gpu"
                                traceColor: theme.colors.cyan
                                scrubIndex: backend.scrubIndex
                            }
                        }

                        // Card 3: Memory & zRAM
                        TelemetryCard {
                            objectName: "cardMemory"
                            cardId: "memory"
                            cardTitle: qsTr("Memory & zRAM")
                            badgeText: backend.currentSample.ramSpec && backend.currentSample.ramSpec.state === "Restricted"
                                       ? qsTr("Unlock RAM Spec") : ""
                            badgeColor: theme.colors.orange
                            badgeActionable: true
                            onBadgeClicked: settingsPopup.open()

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.ramTotalMb)
                                          ? win.fmt((backend.currentSample.ramUsedMb.value / Math.max(1, backend.currentSample.ramTotalMb.value)) * 100.0, 0) + "%"
                                          : win.sensorText(backend.currentSample.ramUsedMb, "", 0)
                                    font.family: win.monoFamily
                                    font.pixelSize: 26
                                    font.bold: true
                                    color: theme.colors.green
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.ramTotalMb)
                                          ? win.fmtGiB(backend.currentSample.ramUsedMb.value) + " / " + win.fmtGiB(backend.currentSample.ramTotalMb.value)
                                          : ""
                                    font.family: win.monoFamily
                                    font.pixelSize: win.baseFontSize - 1
                                    color: theme.foreground
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: win.sensorMeasured(backend.currentSample.zramOrigMb)
                                      ? qsTr("zRAM %1 → %2 · PSI %3%")
                                        .arg(win.fmt(backend.currentSample.zramOrigMb.value, 0) + " MiB")
                                        .arg(win.fmt(backend.currentSample.zramUsedMb.value, 0) + " MiB")
                                        .arg(win.fmt(backend.currentSample.psiMemSome10 ? backend.currentSample.psiMemSome10.value : 0, 1))
                                      : qsTr("Swap %1 / %2 · PSI %3%")
                                        .arg(win.fmtGiB(backend.currentSample.swapUsedMb ? backend.currentSample.swapUsedMb.value : 0))
                                        .arg(win.fmtGiB(backend.currentSample.swapTotalMb ? backend.currentSample.swapTotalMb.value : 0))
                                        .arg(win.fmt(backend.currentSample.psiMemSome10 ? backend.currentSample.psiMemSome10.value : 0, 1))
                                font.family: win.monoFamily
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.foreground
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                text: backend.currentSample.ramSpecText
                                      ? backend.currentSample.ramSpecText
                                      : (backend.currentSample.ramSpec && backend.currentSample.ramSpec.state === "Restricted"
                                         ? qsTr("Restricted · enable sensor access in Settings")
                                         : (backend.currentSample.ramSpec ? backend.currentSample.ramSpec.detail : ""))
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "mem"
                                traceColor: theme.colors.green
                                scrubIndex: backend.scrubIndex
                            }
                        }

                        // Card 4: Disk I/O
                        TelemetryCard {
                            objectName: "cardDisk"
                            cardId: "disk"
                            cardTitle: qsTr("Disk I/O")
                            badgeText: backend.currentSample.primaryDisk || ""
                            badgeColor: theme.colors.orange

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.diskReadMbps)
                                          ? win.fmt(backend.currentSample.diskReadMbps.value + backend.currentSample.diskWriteMbps.value, 1) + " MB/s"
                                          : win.sensorText(backend.currentSample.diskReadMbps, "", 1)
                                    font.family: win.monoFamily
                                    font.pixelSize: 24
                                    font.bold: true
                                    color: theme.colors.orange
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.diskBusyPct)
                                          ? qsTr("%1% busy").arg(win.fmt(backend.currentSample.diskBusyPct.value, 0))
                                          : ""
                                    font.family: win.monoFamily
                                    font.pixelSize: win.baseFontSize - 1
                                    color: theme.foreground
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("R %1 · W %2 MB/s · %3 IOPS")
                                    .arg(win.fmt(backend.currentSample.diskReadMbps ? backend.currentSample.diskReadMbps.value : 0, 1))
                                    .arg(win.fmt(backend.currentSample.diskWriteMbps ? backend.currentSample.diskWriteMbps.value : 0, 1))
                                    .arg(win.fmt(backend.currentSample.diskIops ? backend.currentSample.diskIops.value : 0, 0))
                                font.family: win.monoFamily
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.foreground
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                text: win.sensorMeasured(backend.currentSample.psiIoSome10)
                                      ? qsTr("PSI IO some %1% · full %2%")
                                        .arg(win.fmt(backend.currentSample.psiIoSome10.value, 2))
                                        .arg(win.fmt(backend.currentSample.psiIoFull10.value, 2))
                                      : qsTr("PSI IO unavailable")
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "diskRead"
                                secondaryKey: "diskWrite"
                                autoScale: true
                                traceColor: theme.colors.orange
                                secondaryColor: theme.colors.yellow
                                scrubIndex: backend.scrubIndex
                            }
                        }

                        // Card 5: Network
                        TelemetryCard {
                            objectName: "cardNetwork"
                            cardId: "network"
                            cardTitle: qsTr("Network")
                            badgeText: backend.currentSample.primaryNic || ""
                            badgeColor: theme.colors.blue

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.netRxMbps)
                                          ? win.fmt(backend.currentSample.netRxMbps.value, 2) + " Mbps"
                                          : win.sensorText(backend.currentSample.netRxMbps, "", 1)
                                    font.family: win.monoFamily
                                    font.pixelSize: 24
                                    font.bold: true
                                    color: theme.colors.blue
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.netTxMbps)
                                          ? "↑ " + win.fmt(backend.currentSample.netTxMbps.value, 2)
                                          : ""
                                    font.family: win.monoFamily
                                    font.pixelSize: win.baseFontSize - 1
                                    color: theme.colors.magenta
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("RX %1 Mbps · TX %2 Mbps")
                                    .arg(win.fmt(backend.currentSample.netRxMbps ? backend.currentSample.netRxMbps.value : 0, 2))
                                    .arg(win.fmt(backend.currentSample.netTxMbps ? backend.currentSample.netTxMbps.value : 0, 2))
                                font.family: win.monoFamily
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.foreground
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Drops %1 · Errors %2")
                                    .arg(backend.currentSample.netDrops || 0)
                                    .arg(backend.currentSample.netErrors || 0)
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "netRx"
                                secondaryKey: "netTx"
                                autoScale: true
                                traceColor: theme.colors.blue
                                secondaryColor: theme.colors.magenta
                                scrubIndex: backend.scrubIndex
                            }
                        }

                        // Card 6: Power & Thermals
                        TelemetryCard {
                            objectName: "cardPower"
                            cardId: "power"
                            cardTitle: qsTr("Power & Thermals")
                            badgeText: backend.currentSample.cpuPowerW && backend.currentSample.cpuPowerW.state === "Restricted"
                                       ? qsTr("Enable CPU Watts") : ""
                            badgeColor: theme.colors.red
                            badgeActionable: true
                            onBadgeClicked: settingsPopup.open()

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.cpuPowerW)
                                          ? win.fmt(backend.currentSample.cpuPowerW.value, 1) + " W"
                                          : (win.sensorMeasured(backend.currentSample.batteryPowerW)
                                             ? win.fmt(backend.currentSample.batteryPowerW.value, 1) + " W"
                                             : win.sensorText(backend.currentSample.cpuPowerW, " W", 1))
                                    font.family: win.monoFamily
                                    font.pixelSize: 24
                                    font.bold: true
                                    color: theme.colors.yellow
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: win.sensorMeasured(backend.currentSample.cpuTempC)
                                          ? win.fmt(backend.currentSample.cpuTempC.value, 0) + " °C"
                                          : win.sensorText(backend.currentSample.cpuTempC, " °C", 0)
                                    font.family: win.monoFamily
                                    font.pixelSize: 18
                                    font.bold: true
                                    color: theme.colors.red
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: (win.sensorMeasured(backend.currentSample.batteryPct)
                                       ? qsTr("Bat %1% (%2)").arg(win.fmt(backend.currentSample.batteryPct.value, 0)).arg(backend.currentSample.batteryStatus || "")
                                       : qsTr("AC Power"))
                                      + " · "
                                      + (win.sensorMeasured(backend.currentSample.fanRpm)
                                         ? qsTr("%1 RPM").arg(win.fmt(backend.currentSample.fanRpm.value, 0))
                                         : qsTr("Fan n/a"))
                                font.family: win.monoFamily
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.foreground
                                elide: Text.ElideRight
                            }

                            Label {
                                Layout.fillWidth: true
                                text: win.sensorMeasured(backend.currentSample.cpuPowerW)
                                      ? qsTr("CPU RAPL %1 W · GPU %2")
                                        .arg(win.fmt(backend.currentSample.cpuPowerW.value, 1))
                                        .arg(win.sensorText(backend.currentSample.gpuPowerW, " W", 1))
                                      : (backend.currentSample.cpuPowerW && backend.currentSample.cpuPowerW.state === "Restricted"
                                         ? qsTr("Restricted · enable sensor access in Settings")
                                         : (backend.currentSample.cpuPowerW ? backend.currentSample.cpuPowerW.detail : ""))
                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "power"
                                maxValue: 65
                                autoScale: true
                                traceColor: theme.colors.yellow
                                scrubIndex: backend.scrubIndex
                            }
                        }
                    }

                    FocusView {
                        objectName: "focusView"
                        visible: backend.focusedCard !== ""
                        anchors.fill: parent
                        baseFontSize: win.baseFontSize
                        monoFamily: win.monoFamily
                        fmtFn: win.fmt
                        fmtGiBFn: win.fmtGiB
                        sensorMeasuredFn: win.sensorMeasured
                        sensorTextFn: win.sensorText
                    }
                }

                // Workspace 2: Black Box (Scrub/Replay, Spikes & Trace Export/Import)
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10

                        TelemetryCard {
                            Layout.fillHeight: false
                            Layout.preferredHeight: 220
                            cardTitle: qsTr("Multi-Channel Black Box Timeline")
                            badgeText: backend.historyWindowText
                            badgeColor: theme.accent

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                Label { text: qsTr("CPU"); color: theme.accent; font.bold: true; font.pixelSize: win.baseFontSize - 1 }
                                Label { text: qsTr("GPU"); color: theme.colors.cyan; font.bold: true; font.pixelSize: win.baseFontSize - 1 }
                                Label { text: qsTr("RAM"); color: theme.colors.green; font.bold: true; font.pixelSize: win.baseFontSize - 1 }
                                Label { text: qsTr("Disk"); color: theme.colors.orange; font.bold: true; font.pixelSize: win.baseFontSize - 1 }
                                Item { Layout.fillWidth: true }

                                NavPill {
                                    text: qsTr("Diff Windows")
                                    onClicked: backend.compareTraceWindows()
                                }
                                NavPill {
                                    text: qsTr("Diff File")
                                    onClicked: backend.compareWithTraceFile(win)
                                }
                                NavPill {
                                    objectName: "exportButton"
                                    text: qsTr("Export .vitals.json")
                                    onClicked: backend.exportTrace(win)
                                }
                                NavPill {
                                    objectName: "importButton"
                                    text: qsTr("Import Trace")
                                    onClicked: backend.importTrace(win)
                                }
                            }

                            Rectangle {
                                visible: backend.traceDiff && backend.traceDiff.valid === true
                                Layout.fillWidth: true
                                Layout.preferredHeight: 34
                                radius: Math.min(4, theme.radius)
                                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                                border.color: theme.accent
                                border.width: 1
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 10
                                    Label {
                                        text: backend.traceDiffLabel
                                        font.bold: true
                                        font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        font.family: win.monoFamily
                                        font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                        elide: Text.ElideRight
                                        text: qsTr("ΔCPU %1% · ΔGPU %2% · ΔRAM %3% · ΔTemp %4°C · ΔSpikes %5")
                                            .arg(win.fmt(backend.traceDiff.deltaCpuAvg || 0, 1))
                                            .arg(win.fmt(backend.traceDiff.deltaGpuAvg || 0, 1))
                                            .arg(win.fmt(backend.traceDiff.deltaRamAvg || 0, 1))
                                            .arg(win.fmt(backend.traceDiff.deltaTempAvg || 0, 1))
                                            .arg(backend.traceDiff.deltaSpikes || 0)
                                    }
                                    NavPill {
                                        text: qsTr("Close")
                                        implicitHeight: 22
                                        onClicked: backend.clearTraceDiff()
                                    }
                                }
                            }

                            MeterGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                LayoutMirroring.enabled: false
                                series: backend.timelineSeries
                                metricKey: "cpu"
                                multiChannel: true
                                interactiveScrub: true
                                maxPoints: -1
                                scrubIndex: backend.scrubIndex
                                onClickedIndex: function(idx) { backend.scrubTo(idx) }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 10

                            // Spike & Gap Log
                            TelemetryCard {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 480
                                Layout.fillHeight: true
                                cardTitle: qsTr("Detected Spikes & Gaps")
                                badgeText: qsTr("%Ln events", "", backend.spikes.length)
                                badgeColor: backend.spikes.length > 0 ? theme.colors.yellow : theme.colors.muted

                                ListView {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 4
                                    model: backend.spikes

                                    delegate: Rectangle {
                                        required property var modelData
                                        width: ListView.view.width
                                        height: 44
                                        radius: Math.min(4, theme.radius)
                                        color: backend.scrubIndex === modelData.sampleIndex ? theme.colors.selection : "transparent"
                                        border.color: theme.bezelBorder
                                        border.width: 1

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            spacing: 8

                                            Rectangle {
                                                Layout.preferredWidth: 8
                                                Layout.preferredHeight: 8
                                                radius: 4
                                                color: modelData.severity === "critical" ? theme.colors.red : theme.colors.yellow
                                            }
                                            Label {
                                                text: modelData.timeText || ""
                                                font.family: win.monoFamily
                                                font.pixelSize: win.baseFontSize - 1
                                                color: theme.colors.dark_foreground || theme.foreground
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.summary || ""
                                                font.pixelSize: win.baseFontSize - 1
                                                color: theme.foreground
                                                elide: Text.ElideRight
                                            }
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: backend.scrubTo(modelData.sampleIndex)
                                        }
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    visible: backend.spikes.length === 0
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    wrapMode: Text.Wrap
                                    text: qsTr("No spikes or gaps in the recorded buffer yet. Enable vitalsd in Settings for always-on capture.")
                                    color: theme.colors.dark_foreground || theme.foreground
                                }
                            }

                            // Selected Tick Snapshot Inspector
                            TelemetryCard {
                                Layout.fillWidth: false
                                Layout.preferredWidth: 360
                                Layout.fillHeight: true
                                cardTitle: qsTr("Tick Snapshot")
                                badgeText: backend.selectedTimestampText
                                badgeColor: theme.accent

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Top Processes at Selected Tick")
                                    font.pixelSize: win.baseFontSize - 1
                                    font.bold: true
                                    color: theme.colors.dark_foreground || theme.foreground
                                }

                                ListView {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 4
                                    model: backend.currentSample.topProcesses || []

                                    delegate: Rectangle {
                                        required property var modelData
                                        width: ListView.view.width
                                        height: 32
                                        radius: Math.min(4, theme.radius)
                                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 8
                                            spacing: 8

                                            Label {
                                                Layout.fillWidth: true
                                                text: (modelData.name || "") + " (" + (modelData.pid || 0) + ")"
                                                font.family: win.monoFamily
                                                font.pixelSize: win.baseFontSize - 1
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                text: win.fmt(modelData.cpuPct || 0, 1) + "% · " + win.fmt(modelData.rssMb || 0, 0) + " MiB"
                                                font.family: win.monoFamily
                                                font.pixelSize: win.baseFontSize - 1
                                                color: theme.accent
                                            }
                                        }
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: !(backend.currentSample.topProcesses && backend.currentSample.topProcesses.length > 0)
                                    text: qsTr("Waiting for process telemetry...")
                                    color: theme.colors.dark_foreground || theme.foreground
                                }
                            }
                        }
                    }
                }

                // Workspace 3: Workloads (Apps, Processes, Services + Detail Drawer)
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10

                        // Toolbar: Search + Filter Pills + Sort Pills
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            TextField {
                                id: searchField
                                objectName: "searchField"
                                Layout.fillWidth: true
                                implicitHeight: 34
                                topPadding: 6
                                bottomPadding: 6
                                placeholderText: qsTr("Filter workloads by name, PID, cmdline, or unit (/)")
                                Material.roundedScale: theme.radius
                                text: backend.workloadSearch
                                onTextChanged: backend.setWorkloadSearch(text)
                                Keys.onEscapePressed: searchField.focus = false
                            }

                            NavPill {
                                text: qsTr("Apps")
                                active: backend.workloadFilter === "apps"
                                onClicked: backend.setWorkloadFilter("apps")
                            }
                            NavPill {
                                text: qsTr("Processes")
                                active: backend.workloadFilter === "processes"
                                onClicked: backend.setWorkloadFilter("processes")
                            }
                            NavPill {
                                text: qsTr("Services")
                                active: backend.workloadFilter === "services"
                                onClicked: backend.setWorkloadFilter("services")
                            }

                            NavPill {
                                visible: backend.workloadFilter !== "services"
                                text: qsTr("Sort: CPU")
                                active: backend.workloadSort === "cpu"
                                onClicked: backend.setWorkloadSort("cpu")
                            }
                            NavPill {
                                visible: backend.workloadFilter !== "services"
                                text: qsTr("Sort: RAM")
                                active: backend.workloadSort === "ram"
                                onClicked: backend.setWorkloadSort("ram")
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 10

                            // Main Table
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                color: theme.cardBackground
                                border.color: theme.bezelBorder
                                border.width: 1
                                radius: theme.radius

                                ListView {
                                    id: workloadsList
                                    objectName: "workloadsList"
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    clip: true
                                    spacing: 3
                                    model: backend.workloadRows

                                    delegate: Rectangle {
                                        required property int index
                                        required property var modelData
                                        readonly property bool isSelected: backend.drawerOpen
                                            && ((modelData.kind === "service" && backend.selectedUnit === modelData.unit && backend.selectedServiceScope === modelData.scope)
                                                || (modelData.kind !== "service" && backend.selectedPid === modelData.pid))
                                        width: ListView.view.width
                                        height: 44
                                        radius: Math.min(4, theme.radius)
                                        color: isSelected ? theme.colors.selection : "transparent"

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            spacing: 10

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.name || modelData.unit || ""
                                                font.bold: true
                                                font.pixelSize: win.baseFontSize
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                Layout.preferredWidth: 200
                                                text: win.workloadSubtitle(modelData)
                                                font.family: win.monoFamily
                                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                                color: theme.colors.dark_foreground || theme.foreground
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                Layout.preferredWidth: 150
                                                horizontalAlignment: Text.AlignRight
                                                text: win.workloadMetric(modelData)
                                                font.family: win.monoFamily
                                                font.pixelSize: win.baseFontSize - 1
                                                color: theme.accent
                                            }
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                win.pendingKillSignal = ""
                                                workloadsList.currentIndex = index
                                                backend.selectWorkload(modelData.kind, modelData.pid || 0,
                                                                       modelData.starttime || 0,
                                                                       modelData.unit || "", modelData.scope || "")
                                            }
                                        }
                                    }
                                }

                                Label {
                                    anchors.centerIn: parent
                                    visible: workloadsList.count === 0
                                    text: qsTr("No matching workloads")
                                    color: theme.colors.dark_foreground || theme.foreground
                                }
                            }

                            // Inline Detail Drawer
                            Rectangle {
                                id: detailDrawer
                                objectName: "detailDrawer"
                                visible: backend.drawerOpen
                                Layout.preferredWidth: 340
                                Layout.fillHeight: true
                                color: theme.cardBackground
                                border.color: theme.accent
                                border.width: 1
                                radius: theme.radius

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 8

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: backend.selectedDetail.name || backend.selectedDetail.unit || qsTr("Detail")
                                            font.pixelSize: 18
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }
                                        NavPill {
                                            text: qsTr("Close")
                                            implicitHeight: 26
                                            onClicked: {
                                                win.pendingKillSignal = ""
                                                backend.closeDrawer()
                                            }
                                        }
                                    }

                                    // Process/App Detail Body
                                    ColumnLayout {
                                        visible: backend.selectedKind !== "service"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        spacing: 6

                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("PID %1 · Starttime %2 · User %3")
                                                .arg(backend.selectedDetail.pid || 0)
                                                .arg(backend.selectedDetail.starttime || 0)
                                                .arg(backend.selectedDetail.user || "")
                                            font.family: win.monoFamily
                                            font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                            color: theme.accent
                                            wrapMode: Text.Wrap
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: backend.selectedDetail.cmdline || ""
                                            font.family: win.monoFamily
                                            font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                            wrapMode: Text.Wrap
                                            maximumLineCount: 3
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Cgroup: %1").arg(backend.selectedDetail.cgroup || qsTr("n/a"))
                                            font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                            color: theme.colors.dark_foreground || theme.foreground
                                            wrapMode: Text.Wrap
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("RSS %1 · PSS %2 · Swap %3")
                                                .arg(win.sensorText(backend.selectedDetail.rssMb, " MiB", 1))
                                                .arg(win.sensorText(backend.selectedDetail.pssMb, " MiB", 1))
                                                .arg(win.sensorText(backend.selectedDetail.swapMb, " MiB", 1))
                                            font.family: win.monoFamily
                                            font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                            wrapMode: Text.Wrap
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("I/O Read %1 · Write %2")
                                                .arg(win.sensorText(backend.selectedDetail.ioReadMb, " MiB", 1))
                                                .arg(win.sensorText(backend.selectedDetail.ioWriteMb, " MiB", 1))
                                            font.family: win.monoFamily
                                            font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                            wrapMode: Text.Wrap
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Open Sockets & Ports (%1)").arg(backend.selectedDetail.socketsDetail || "")
                                            font.bold: true
                                            font.pixelSize: win.baseFontSize - 1
                                        }

                                        ListView {
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            clip: true
                                            spacing: 3
                                            model: backend.selectedDetail.sockets || []
                                            delegate: Label {
                                                required property var modelData
                                                width: ListView.view.width
                                                text: modelData.protocol + " " + modelData.localAddress + ":" + modelData.localPort + " (" + modelData.state + ")"
                                                font.family: win.monoFamily
                                                font.pixelSize: Math.max(10, win.baseFontSize - 2)
                                                elide: Text.ElideRight
                                            }
                                        }

                                        // Confirmation banner before signal delivery
                                        Rectangle {
                                            visible: win.pendingKillSignal !== ""
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 54
                                            radius: Math.min(4, theme.radius)
                                            color: Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.16)
                                            border.color: theme.colors.red
                                            border.width: 1

                                            ColumnLayout {
                                                anchors.fill: parent
                                                anchors.margins: 6
                                                spacing: 4
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: qsTr("Send %1 to PID %2?").arg(win.pendingKillSignal).arg(backend.selectedPid)
                                                    font.pixelSize: Math.max(10, win.baseFontSize - 1)
                                                    font.bold: true
                                                }
                                                RowLayout {
                                                    spacing: 6
                                                    NavPill {
                                                        text: qsTr("Confirm")
                                                        active: true
                                                        activeColor: theme.colors.red
                                                        implicitHeight: 24
                                                        onClicked: {
                                                            var sig = win.pendingKillSignal
                                                            win.pendingKillSignal = ""
                                                            backend.signalSelectedProcess(sig)
                                                        }
                                                    }
                                                    NavPill {
                                                        text: qsTr("Cancel")
                                                        implicitHeight: 24
                                                        onClicked: win.pendingKillSignal = ""
                                                    }
                                                }
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6
                                            NavPill {
                                                Layout.fillWidth: true
                                                text: qsTr("SIGTERM")
                                                onClicked: win.pendingKillSignal = "SIGTERM"
                                            }
                                            NavPill {
                                                Layout.fillWidth: true
                                                text: qsTr("SIGKILL")
                                                onClicked: win.pendingKillSignal = "SIGKILL"
                                            }
                                            NavPill {
                                                Layout.fillWidth: true
                                                text: qsTr("Pause")
                                                onClicked: backend.signalSelectedProcess("SIGSTOP")
                                            }
                                        }
                                    }

                                    // Service Detail Body
                                    ColumnLayout {
                                        visible: backend.selectedKind === "service"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        spacing: 8

                                        Label {
                                            Layout.fillWidth: true
                                            text: backend.selectedDetail.description || ""
                                            wrapMode: Text.Wrap
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Scope: %1 · State: %2 (%3)")
                                                .arg(backend.selectedDetail.scope || "")
                                                .arg(backend.selectedDetail.activeState || "")
                                                .arg(backend.selectedDetail.subState || "")
                                            font.family: win.monoFamily
                                            font.pixelSize: win.baseFontSize - 1
                                        }
                                        Item { Layout.fillHeight: true }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6
                                            NavPill {
                                                Layout.fillWidth: true
                                                text: qsTr("Start")
                                                onClicked: backend.controlSelectedService("start")
                                            }
                                            NavPill {
                                                Layout.fillWidth: true
                                                text: qsTr("Restart")
                                                onClicked: backend.controlSelectedService("restart")
                                            }
                                            NavPill {
                                                Layout.fillWidth: true
                                                text: qsTr("Stop")
                                                onClicked: backend.controlSelectedService("stop")
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Workspace 4: Hardware & Footprint
                FootprintView {
                    id: footprintView
                    objectName: "footprintView"
                    baseFontSize: win.baseFontSize
                    monoFamily: win.monoFamily
                    fmtFn: win.fmt
                }

                // Workspace 5: Probe
                ProbeView {
                    id: probeView
                    objectName: "probeView"
                    baseFontSize: win.baseFontSize
                    monoFamily: win.monoFamily
                    fmtFn: win.fmt
                }
            }
        }
    }

    // Settings Popup (Themes, Meters, vitalsd.service, Sensor Access Helper, Super+Shift+T)
    Popup {
        id: settingsPopup
        objectName: "settingsPopup"
        anchors.centerIn: Overlay.overlay
        width: Math.min(640, win.width - 48)
        modal: true
        focus: true
        padding: 20
        background: Rectangle {
            color: theme.background
            border.color: theme.bezelBorder
            border.width: theme.isRetroPreset ? 2 : 1
            radius: theme.radius
        }

        ColumnLayout {
            width: settingsPopup.availableWidth
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Vitals Settings")
                    font.pixelSize: 20
                    font.bold: true
                }
                NavPill {
                    text: qsTr("Done")
                    active: true
                    onClicked: settingsPopup.close()
                }
            }

            Label {
                text: qsTr("Theme Preset (T)")
                font.bold: true
                color: theme.colors.dark_foreground || theme.foreground
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 3
                columnSpacing: 6
                rowSpacing: 6

                Repeater {
                    model: theme.availableThemes
                    delegate: NavPill {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.name
                        active: theme.themeId === modelData.id
                        onClicked: theme.themeId = modelData.id
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Meter Visualization (M)")
                }
                NavPill {
                    text: qsTr("Smooth")
                    active: !theme.segmentedMeters
                    onClicked: theme.meterStyle = "smooth"
                }
                NavPill {
                    text: qsTr("Segmented LED")
                    active: theme.segmentedMeters
                    onClicked: theme.meterStyle = "segmented"
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Black Box Retention Window")
                }
                NavPill {
                    text: "30m"
                    active: settings.retentionMinutes === 30
                    onClicked: settings.retentionMinutes = 30
                }
                NavPill {
                    text: "1h"
                    active: settings.retentionMinutes === 60
                    onClicked: settings.retentionMinutes = 60
                }
                NavPill {
                    text: "2h"
                    active: settings.retentionMinutes === 120
                    onClicked: settings.retentionMinutes = 120
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Show Vitals self-monitoring overhead")
                }
                Switch {
                    checked: settings.selfMonitorEnabled
                    onToggled: settings.selfMonitorEnabled = checked
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.bezelBorder }

            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Background Recorder Service (vitalsd.service)"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        text: settings.daemonMessage
                        font.pixelSize: Math.max(10, win.baseFontSize - 2)
                        color: theme.colors.dark_foreground || theme.foreground
                        wrapMode: Text.Wrap
                    }
                }
                Switch {
                    enabled: !settings.daemonBusy
                    checked: settings.daemonServiceEnabled
                    onToggled: settings.setDaemonServiceEnabled(checked)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Sensor Access (RAPL CPU Watts & SMBIOS RAM Specs)"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        text: settings.sensorAccessMessage
                        font.pixelSize: Math.max(10, win.baseFontSize - 2)
                        color: theme.colors.dark_foreground || theme.foreground
                        wrapMode: Text.Wrap
                    }
                }
                NavPill {
                    enabled: !settings.sensorAccessBusy
                    text: settings.sensorAccessEnabled ? qsTr("Revoke") : qsTr("Enable Sensor Access")
                    active: !settings.sensorAccessEnabled
                    onClicked: settings.sensorAccessEnabled ? settings.revokeSensorAccess() : settings.enableSensorAccess()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label { text: qsTr("Bind Super+Shift+T to Vitals (Opt-In)"); font.bold: true }
                    Label {
                        Layout.fillWidth: true
                        text: settings.bindingsMessage !== "" ? settings.bindingsMessage
                              : qsTr("Backs up ~/.config/hypr/bindings.lua and restores btop cleanly when toggled off")
                        font.pixelSize: Math.max(10, win.baseFontSize - 2)
                        color: theme.colors.dark_foreground || theme.foreground
                        wrapMode: Text.Wrap
                    }
                }
                Switch {
                    checked: settings.superShiftTBound
                    onToggled: settings.setSuperShiftTBound(checked)
                }
            }
        }
    }

    // Keyboard Shortcuts Help Overlay (?)
    Popup {
        id: helpPopup
        objectName: "helpPopup"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.bezelBorder
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard Shortcuts")
                font.pixelSize: 18
                font.bold: true
            }

            Repeater {
                model: [
                    { keys: "1 – 5", action: qsTr("Switch workspaces (Vitals / Black Box / Workloads / Footprint / Probe)") },
                    { keys: "Space", action: qsTr("Pause or resume live sampling") },
                    { keys: "Left / Right", action: qsTr("Scrub Black Box timeline") },
                    { keys: "L", action: qsTr("Jump back to live tail") },
                    { keys: "M", action: qsTr("Toggle Smooth / Segmented LED meters") },
                    { keys: "T", action: qsTr("Cycle theme preset") },
                    { keys: "/", action: qsTr("Search workloads") },
                    { keys: "S", action: qsTr("Open or close settings") },
                    { keys: "?", action: qsTr("Show or hide shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 20
                    Label {
                        Layout.preferredWidth: 96
                        text: modelData.keys
                        color: theme.accent
                        font.family: win.monoFamily
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
