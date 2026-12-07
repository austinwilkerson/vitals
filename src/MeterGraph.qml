import QtQuick

Item {
    id: root

    property var series: []
    property string metricKey: "cpu"
    property string secondaryKey: ""
    property real maxValue: 100
    property bool autoScale: false
    property color traceColor: theme.accent
    property color secondaryColor: theme.colors.cyan
    property bool segmented: theme.segmentedMeters
    property int scrubIndex: -1
    property bool interactiveScrub: false
    property int maxPoints: 72
    property bool multiChannel: false
    property bool showGrid: true

    signal clickedIndex(int index)

    readonly property int totalCount: root.series ? root.series.length : 0
    readonly property int startIdx: root.maxPoints > 0 && root.totalCount > root.maxPoints
                                    ? (root.totalCount - root.maxPoints)
                                    : 0
    readonly property int visibleCount: Math.max(0, root.totalCount - root.startIdx)

    onSeriesChanged: canvas.requestPaint()
    onSegmentedChanged: canvas.requestPaint()
    onScrubIndexChanged: canvas.requestPaint()
    onTraceColorChanged: canvas.requestPaint()
    onSecondaryColorChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Connections {
        target: theme
        function onChanged() { canvas.requestPaint() }
        function onMeterStyleChanged() { canvas.requestPaint() }
    }

    function rgbaStr(c, a) {
        return "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + ","
               + Math.round(c.b * 255) + "," + a + ")"
    }

    function computeCeiling() {
        if (!root.autoScale)
            return Math.max(1, root.maxValue)
        let peak = 1.0
        for (let i = root.startIdx; i < root.totalCount; ++i) {
            const pt = root.series[i]
            if (!pt) continue
            const v1 = pt[root.metricKey]
            if (typeof v1 === "number" && v1 > peak)
                peak = v1
            if (root.secondaryKey !== "") {
                const v2 = pt[root.secondaryKey]
                if (typeof v2 === "number" && v2 > peak)
                    peak = v2
            }
        }
        return peak * 1.15
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative

        onPaint: {
            const ctx = getContext("2d")
            const w = width
            const h = height
            ctx.clearRect(0, 0, w, h)
            if (w <= 2 || h <= 2)
                return

            const fg = theme.foreground
            const muted = theme.colors.muted || fg
            const warnColor = theme.colors.yellow || "#e0af68"
            const critColor = theme.colors.red || "#f7768e"
            const ceil = root.computeCeiling()

            if (root.showGrid) {
                ctx.strokeStyle = root.rgbaStr(fg, theme.light ? 0.12 : 0.08)
                ctx.lineWidth = 1
                const lines = h >= 80 ? 3 : 2
                for (let g = 1; g <= lines; ++g) {
                    const gy = Math.round(h * g / (lines + 1)) + 0.5
                    ctx.beginPath()
                    ctx.moveTo(0, gy)
                    ctx.lineTo(w, gy)
                    ctx.stroke()
                }
            }

            if (root.visibleCount <= 0) {
                ctx.strokeStyle = root.rgbaStr(muted, 0.25)
                ctx.lineWidth = 1
                ctx.beginPath()
                ctx.moveTo(0, h - 1.5)
                ctx.lineTo(w, h - 1.5)
                ctx.stroke()
                return
            }

            const count = root.visibleCount
            const start = root.startIdx

            if (root.segmented) {
                const cols = root.maxPoints > 0
                             ? Math.min(root.maxPoints, Math.max(12, Math.floor(w / 7)))
                             : Math.min(count, Math.max(16, Math.floor(w / 6)))
                const colW = w / cols
                const barW = Math.max(2, colW - (colW > 5 ? 2 : 1))
                const segStep = h >= 80 ? 6 : 5
                const segRows = Math.max(4, Math.floor(h / segStep))
                const segH = Math.max(2, (h / segRows) - 1.5)

                for (let c = 0; c < cols; ++c) {
                    const sampleOffset = cols <= 1 ? 0 : Math.floor(c * count / cols)
                    const idx = start + Math.min(count - 1, sampleOffset)
                    const pt = root.series[idx]
                    const x = c * colW + (colW - barW) * 0.5
                    const isGap = pt && pt.gap === true

                    if (isGap) {
                        ctx.fillStyle = root.rgbaStr(warnColor, 0.22)
                        ctx.fillRect(x, 0, barW, h)
                        continue
                    }

                    const rawVal = pt ? pt[root.metricKey] : -1
                    const hasVal = (typeof rawVal === "number" && rawVal >= 0)
                    const ratio = hasVal ? Math.max(0, Math.min(1, rawVal / ceil)) : 0
                    let litCount = hasVal ? Math.round(ratio * segRows) : 0
                    if (hasVal && rawVal > 0 && litCount === 0)
                        litCount = 1

                    for (let r = 0; r < segRows; ++r) {
                        const y = h - (r + 1) * (h / segRows)
                        const segRatio = (r + 1) / segRows
                        if (r < litCount) {
                            if (segRatio >= 0.90)
                                ctx.fillStyle = critColor.toString()
                            else if (segRatio >= 0.72)
                                ctx.fillStyle = warnColor.toString()
                            else
                                ctx.fillStyle = root.traceColor.toString()
                        } else {
                            ctx.fillStyle = root.rgbaStr(fg, theme.light ? 0.10 : 0.06)
                        }
                        ctx.fillRect(x, y, barW, segH)
                    }
                }
            } else {
                const stepX = count > 1 ? (w / (count - 1)) : w

                const drawTrace = function(key, lineColor, fillAlpha) {
                    ctx.strokeStyle = lineColor.toString()
                    ctx.lineWidth = root.multiChannel ? 1.8 : 2.0
                    let points = []

                    const flushSegment = function() {
                        if (points.length === 0)
                            return
                        if (fillAlpha > 0 && points.length >= 2) {
                            ctx.save()
                            ctx.beginPath()
                            ctx.moveTo(points[0].x, h)
                            for (let p = 0; p < points.length; ++p)
                                ctx.lineTo(points[p].x, points[p].y)
                            ctx.lineTo(points[points.length - 1].x, h)
                            ctx.closePath()
                            ctx.fillStyle = root.rgbaStr(lineColor, fillAlpha)
                            ctx.fill()
                            ctx.restore()
                        }
                        ctx.beginPath()
                        ctx.moveTo(points[0].x, points[0].y)
                        if (points.length === 1) {
                            ctx.lineTo(points[0].x + 2, points[0].y)
                        } else {
                            for (let k = 1; k < points.length; ++k)
                                ctx.lineTo(points[k].x, points[k].y)
                        }
                        ctx.stroke()
                        points = []
                    }

                    for (let i = 0; i < count; ++i) {
                        const pt = root.series[start + i]
                        const x = count === 1 ? w * 0.5 : (i * stepX)
                        if (!pt || pt.gap === true) {
                            flushSegment()
                            if (pt && pt.gap === true && key === root.metricKey) {
                                ctx.fillStyle = root.rgbaStr(warnColor, 0.22)
                                ctx.fillRect(Math.max(0, x - 2), 0, 4, h)
                            }
                            continue
                        }
                        const val = pt[key]
                        if (typeof val !== "number" || val < 0) {
                            flushSegment()
                            continue
                        }
                        const norm = Math.max(0, Math.min(1, val / ceil))
                        const y = h - 2 - norm * (h - 5)
                        points.push({ x: x, y: y })
                    }
                    flushSegment()
                }

                if (root.multiChannel) {
                    drawTrace("cpu", theme.accent, 0.14)
                    drawTrace("gpu", theme.colors.cyan || "#7dcfff", 0.08)
                    drawTrace("mem", theme.colors.green || "#9ece6a", 0.08)
                    drawTrace("disk", theme.colors.orange || "#ff9e64", 0.0)
                } else {
                    if (root.secondaryKey !== "")
                        drawTrace(root.secondaryKey, root.secondaryColor, 0.06)
                    drawTrace(root.metricKey, root.traceColor, theme.light ? 0.18 : 0.20)
                }
            }

            // Spike indicator pips along top border
            for (let sIdx = 0; sIdx < count; ++sIdx) {
                const sPt = root.series[start + sIdx]
                if (!sPt) continue
                if (sPt.spikeSeverity === "critical" || sPt.spikeSeverity === "warn") {
                    const sx = count <= 1 ? w * 0.5 : (sIdx * w / (count - 1))
                    ctx.fillStyle = (sPt.spikeSeverity === "critical" ? critColor : warnColor).toString()
                    ctx.fillRect(Math.max(0, sx - 1.5), 0, 3, 3)
                }
            }

            // Active Scrub Cursor
            if (root.scrubIndex >= start && root.scrubIndex < root.totalCount) {
                const relIdx = root.scrubIndex - start
                const cx = count <= 1 ? w * 0.5 : (relIdx * w / (count - 1))
                ctx.strokeStyle = theme.foreground.toString()
                ctx.lineWidth = 1.5
                ctx.beginPath()
                ctx.moveTo(cx, 0)
                ctx.lineTo(cx, h)
                ctx.stroke()

                ctx.fillStyle = theme.accent.toString()
                ctx.fillRect(Math.max(0, cx - 3), 0, 6, 5)
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.interactiveScrub && root.visibleCount > 0
        preventStealing: true
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor

        function emitForX(mx) {
            if (root.visibleCount <= 0 || width <= 0)
                return
            const ratio = Math.max(0, Math.min(1, mx / width))
            const rel = Math.round(ratio * Math.max(0, root.visibleCount - 1))
            root.clickedIndex(root.startIdx + rel)
        }

        onPressed: function(mouse) { emitForX(mouse.x) }
        onPositionChanged: function(mouse) { if (pressed) emitForX(mouse.x) }
    }
}
