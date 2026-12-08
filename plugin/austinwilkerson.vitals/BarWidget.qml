import QtQuick
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

BarWidget {
  id: root
  moduleName: "austinwilkerson.vitals"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  property bool popupOpen: false
  readonly property string displayMode: String(setting("mode", "temp-watts") || "temp-watts")
  property bool hasReading: false
  property string verdictSeverity: "healthy"
  property string verdictSummary: ""
  property real cpuPct: 0
  property string cpuStatus: "Unavailable"
  property real gpuPct: 0
  property string gpuStatus: "Unavailable"
  property real ramPct: 0
  property string ramStatus: "Unavailable"
  property real powerWatts: 0
  property string powerStatus: "Unavailable"
  property real peakTempC: 0
  property string tempStatus: "Unavailable"
  property bool daemonActive: false

  function close() { popupOpen = false }

  function plainTextSafe(raw) {
    return String(raw || "").replace(/[<>]/g, "").slice(0, 180)
  }

  function launchVitals() {
    root.close()
    if (root.bar) {
      root.bar.run("omarchy-launch-or-focus '^vitals$' 'uwsm-app -- vitals'")
    }
  }

  function barLabelText() {
    if (!root.hasReading) return strings.t("bar.noData")
    var parts = []
    if (root.verdictSeverity === "critical" || root.verdictSeverity === "warn") {
      parts.push(strings.t("bar.spike"))
    }
    if (root.displayMode === "compact") {
      if (parts.length > 0) return parts[0]
      if (root.tempStatus === "Measured") return Commons.I18n.formatNumber(root.peakTempC, 0) + "°C"
      return "Vitals"
    }
    if (root.displayMode === "cpu-ram") {
      if (root.cpuStatus === "Measured") parts.push("CPU " + Commons.I18n.formatNumber(root.cpuPct, 0) + "%")
      if (root.ramStatus === "Measured") parts.push("RAM " + Commons.I18n.formatNumber(root.ramPct, 0) + "%")
      return parts.length > 0 ? parts.join(" · ") : "Vitals"
    }
    if (root.tempStatus === "Measured") {
      parts.push(Commons.I18n.formatNumber(root.peakTempC, 0) + "°C")
    } else if (root.cpuStatus === "Measured") {
      parts.push("CPU " + Commons.I18n.formatNumber(root.cpuPct, 0) + "%")
    }
    if (root.powerStatus === "Measured") {
      parts.push(Commons.I18n.formatNumber(root.powerWatts, 0) + "W")
    }
    return parts.length > 0 ? parts.join(" · ") : "Vitals"
  }

  function formatMetric(val, unit, status, decimals) {
    if (status === "Restricted") return strings.t("popup.restricted")
    if (status !== "Measured") return strings.t("popup.unavailable")
    return Commons.I18n.formatNumber(val, decimals) + unit
  }

  function applySnapshot(raw) {
    var txt = String(raw || "").trim()
    if (txt === "" || txt.length > 65536) return
    try {
      var data = JSON.parse(txt)
      if (!data || typeof data !== "object") return
      var sample = data.sample || {}
      var verdict = data.verdict || {}

      root.daemonActive = data.daemonActive === true
      root.verdictSeverity = plainTextSafe(verdict.severity || "healthy")
      root.verdictSummary = plainTextSafe(verdict.summary || "")

      var cpu = sample.cpuTotal || {}
      root.cpuStatus = String(cpu.state || "Unavailable")
      root.cpuPct = Number(cpu.value || 0)

      var gpu = sample.gpuUtil || {}
      root.gpuStatus = String(gpu.state || "Unavailable")
      root.gpuPct = Number(gpu.value || 0)

      var rUsed = sample.ramUsedMb || {}
      var rTot = sample.ramTotalMb || {}
      if (rUsed.state === "Measured" && rTot.state === "Measured" && Number(rTot.value) > 0) {
        root.ramStatus = "Measured"
        root.ramPct = (Number(rUsed.value) / Number(rTot.value)) * 100.0
      } else {
        root.ramStatus = "Unavailable"
        root.ramPct = 0
      }

      var cpuW = sample.cpuPowerW || {}
      var batW = sample.batteryPowerW || {}
      if (cpuW.state === "Measured") {
        root.powerStatus = "Measured"
        root.powerWatts = Number(cpuW.value || 0)
      } else if (batW.state === "Measured") {
        root.powerStatus = "Measured"
        root.powerWatts = Number(batW.value || 0)
      } else if (cpuW.state === "Restricted") {
        root.powerStatus = "Restricted"
        root.powerWatts = 0
      } else {
        root.powerStatus = "Unavailable"
        root.powerWatts = 0
      }

      var cTemp = sample.cpuTempC || {}
      var gTemp = sample.gpuTempC || {}
      if (cTemp.state === "Measured" || gTemp.state === "Measured") {
        root.tempStatus = "Measured"
        root.peakTempC = Math.max(
          cTemp.state === "Measured" ? Number(cTemp.value || 0) : 0,
          gTemp.state === "Measured" ? Number(gTemp.value || 0) : 0
        )
      } else {
        root.tempStatus = "Unavailable"
        root.peakTempC = 0
      }

      root.hasReading = true
    } catch (err) {
    }
  }

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  Process {
    id: snapshotProc
    command: ["vitals", "snapshot", "--json"]
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: root.applySnapshot(text)
    }
  }

  Timer {
    interval: 2500
    running: root.visible
    repeat: true
    triggeredOnStart: true
    onTriggered: if (!snapshotProc.running) snapshotProc.running = true
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.barLabelText()
    active: root.verdictSeverity === "critical" || root.verdictSeverity === "warn"
    tooltipText: strings.t("bar.tooltip").arg(root.verdictSummary !== "" ? root.verdictSummary : "Vitals")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.launchVitals()
      } else {
        root.popupOpen = !root.popupOpen
      }
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(290))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(6)

      Text {
        textFormat: Text.PlainText
        text: "Vitals"
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.subtitle
        font.bold: true
      }

      Text {
        width: parent.width
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        text: root.verdictSummary !== "" ? root.verdictSummary : strings.t("bar.noData")
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.body
      }

      Text {
        textFormat: Text.PlainText
        text: strings.t("popup.cpu") + ": " + root.formatMetric(root.cpuPct, "%", root.cpuStatus, 1)
              + "  ·  " + strings.t("popup.gpu") + ": " + root.formatMetric(root.gpuPct, "%", root.gpuStatus, 0)
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.body
      }

      Text {
        textFormat: Text.PlainText
        text: strings.t("popup.ram") + ": " + root.formatMetric(root.ramPct, "%", root.ramStatus, 0)
              + "  ·  " + strings.t("popup.temp") + ": " + root.formatMetric(root.peakTempC, " °C", root.tempStatus, 0)
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.body
      }

      Text {
        textFormat: Text.PlainText
        text: strings.t("popup.power") + ": " + root.formatMetric(root.powerWatts, " W", root.powerStatus, 1)
              + "  ·  " + strings.t("popup.daemon") + ": "
              + (root.daemonActive ? strings.t("popup.daemonActive") : strings.t("popup.daemonInactive"))
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.body
      }

      Button {
        width: parent.width
        text: strings.t("popup.openApp")
        onClicked: root.launchVitals()
      }
    }
  }
}
