#include "blackbox.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSysInfo>
#include <algorithm>

namespace {

double safePercent(double part, double total) {
    return total > 0.0 ? qBound(0.0, (part / total) * 100.0, 100.0) : 0.0;
}

ProcessBrief topCpuProcess(const TelemetrySample &s) {
    ProcessBrief best;
    for (const auto &p : s.topProcesses) {
        if (p.cpuPct > best.cpuPct)
            best = p;
    }
    return best;
}

ProcessBrief topRamProcess(const TelemetrySample &s) {
    ProcessBrief best;
    for (const auto &p : s.topProcesses) {
        if (p.rssMb > best.rssMb)
            best = p;
    }
    return best;
}

} // namespace

QVariantMap BottleneckVerdict::toMap() const {
    return {
        {"severity", severity},
        {"category", category},
        {"culpritName", culpritName},
        {"culpritPid", culpritPid},
        {"primaryValue", primaryValue},
        {"summary", summary},
    };
}

QVariantMap SpikeEvent::toMap() const {
    return {
        {"startMs", startMs},
        {"endMs", endMs},
        {"peakMs", peakMs},
        {"sampleIndex", sampleIndex},
        {"category", category},
        {"severity", severity},
        {"peakValue", peakValue},
        {"culpritName", culpritName},
        {"summary", summary},
    };
}

QVariantMap CrashMarker::toMap() const {
    return {
        {"timestampMs", timestampMs},
        {"pid", pid},
        {"comm", comm},
        {"fileName", fileName},
    };
}

BlackBoxBuffer::BlackBoxBuffer(int capacity)
    : m_capacity(qMax(10, capacity)) {}

void BlackBoxBuffer::setCapacity(int capacity) {
    m_capacity = qMax(10, capacity);
    while (m_samples.size() > m_capacity)
        m_samples.removeFirst();
}

void BlackBoxBuffer::append(TelemetrySample sample, qint64 expectedIntervalMs) {
    if (!m_samples.isEmpty()) {
        const TelemetrySample &prev = m_samples.constLast();
        const qint64 monoDt = sample.monotonicMs - prev.monotonicMs;
        const qint64 wallDt = sample.timestampMs - prev.timestampMs;
        const qint64 dt = monoDt > 0 ? monoDt : wallDt;
        if (dt > qMax<qint64>(2200, expectedIntervalMs * 2 + expectedIntervalMs / 2)) {
            sample.gapBefore = true;
            sample.gapDurationMs = dt;
        }
    }

    tagSample(sample);
    m_samples.append(std::move(sample));
    while (m_samples.size() > m_capacity)
        m_samples.removeFirst();
}

void BlackBoxBuffer::setSamples(const QList<TelemetrySample> &samples) {
    m_samples.clear();
    m_samples.reserve(qMin(m_capacity, samples.size()));
    const int start = qMax(0, samples.size() - m_capacity);
    for (int i = start; i < samples.size(); ++i) {
        TelemetrySample s = samples[i];
        tagSample(s);
        m_samples.append(std::move(s));
    }
}

void BlackBoxBuffer::clear() {
    m_samples.clear();
}

TelemetrySample BlackBoxBuffer::sampleAt(int index) const {
    if (index < 0 || index >= m_samples.size())
        return {};
    return m_samples.at(index);
}

TelemetrySample BlackBoxBuffer::latest() const {
    if (m_samples.isEmpty())
        return {};
    return m_samples.constLast();
}

void BlackBoxBuffer::tagSample(TelemetrySample &s) {
    QStringList tags;
    if (s.gapBefore)
        tags << "Sample Gap";

    if ((s.cpuTotal.state == SensorState::Measured && s.cpuTotal.value >= 85.0)
        || (s.psiCpuSome10.state == SensorState::Measured && s.psiCpuSome10.value >= 20.0)) {
        tags << "CPU Spike";
    }

    const double vramPct = (s.gpuVramTotalMb.state == SensorState::Measured && s.gpuVramTotalMb.value > 0.0)
                               ? safePercent(s.gpuVramUsedMb.value, s.gpuVramTotalMb.value)
                               : 0.0;
    if ((s.gpuUtil.state == SensorState::Measured && s.gpuUtil.value >= 90.0) || vramPct >= 92.0)
        tags << "GPU Saturation";

    const double ramPct = (s.ramTotalMb.state == SensorState::Measured && s.ramTotalMb.value > 0.0)
                              ? safePercent(s.ramUsedMb.value, s.ramTotalMb.value)
                              : 0.0;
    if ((s.psiMemFull10.state == SensorState::Measured && s.psiMemFull10.value >= 5.0)
        || (s.psiMemSome10.state == SensorState::Measured && s.psiMemSome10.value >= 15.0)
        || ramPct >= 92.0) {
        tags << "Memory Pressure";
    }

    if ((s.psiIoFull10.state == SensorState::Measured && s.psiIoFull10.value >= 5.0)
        || (s.psiIoSome10.state == SensorState::Measured && s.psiIoSome10.value >= 15.0)
        || (s.diskBusyPct.state == SensorState::Measured && s.diskBusyPct.value >= 85.0)) {
        tags << "I/O Stall";
    }

    if ((s.cpuTempC.state == SensorState::Measured && s.cpuTempC.value >= 92.0)
        || (s.gpuTempC.state == SensorState::Measured && s.gpuTempC.value >= 90.0)) {
        tags << "Thermal Throttle";
    }

    s.spikeTags = tags;
}

BottleneckVerdict BlackBoxBuffer::analyzeVerdict(const TelemetrySample &s) {
    BottleneckVerdict v;
    if (s.timestampMs == 0) {
        v.severity = "warming";
        v.category = "Warming";
        v.summary = "Collecting initial baseline sample...";
        return v;
    }

    const double ramPct = (s.ramTotalMb.state == SensorState::Measured && s.ramTotalMb.value > 0.0)
                              ? safePercent(s.ramUsedMb.value, s.ramTotalMb.value)
                              : 0.0;
    const double swapPct = (s.swapTotalMb.state == SensorState::Measured && s.swapTotalMb.value > 0.0)
                               ? safePercent(s.swapUsedMb.value, s.swapTotalMb.value)
                               : 0.0;
    const double vramPct = (s.gpuVramTotalMb.state == SensorState::Measured && s.gpuVramTotalMb.value > 0.0)
                               ? safePercent(s.gpuVramUsedMb.value, s.gpuVramTotalMb.value)
                               : 0.0;

    // Priority 1: Memory pressure / thrashing
    if ((s.psiMemFull10.state == SensorState::Measured && s.psiMemFull10.value >= 5.0)
        || (s.psiMemSome10.state == SensorState::Measured && s.psiMemSome10.value >= 15.0)
        || (ramPct >= 92.0 && swapPct >= 50.0) || ramPct >= 95.0) {
        const ProcessBrief top = topRamProcess(s);
        const bool critical = (s.psiMemFull10.value >= 10.0 || ramPct >= 96.0);
        v.severity = critical ? "critical" : "warn";
        v.category = "Memory";
        v.culpritName = top.name;
        v.culpritPid = top.pid;
        v.primaryValue = ramPct;
        v.summary = localizedVerdictText(v, s);
        return v;
    }

    // Priority 2: Disk / I/O stall
    if ((s.psiIoFull10.state == SensorState::Measured && s.psiIoFull10.value >= 5.0)
        || (s.psiIoSome10.state == SensorState::Measured && s.psiIoSome10.value >= 15.0)
        || (s.diskBusyPct.state == SensorState::Measured && s.diskBusyPct.value >= 85.0)) {
        const bool critical = (s.psiIoFull10.value >= 15.0 || s.diskBusyPct.value >= 95.0);
        v.severity = critical ? "critical" : "warn";
        v.category = "Disk I/O";
        v.primaryValue = qMax(s.diskBusyPct.value, s.psiIoSome10.value);
        v.summary = localizedVerdictText(v, s);
        return v;
    }

    // Priority 3: Thermal throttling / high junction temp
    const double peakTemp = qMax(s.cpuTempC.state == SensorState::Measured ? s.cpuTempC.value : 0.0,
                                 s.gpuTempC.state == SensorState::Measured ? s.gpuTempC.value : 0.0);
    if (peakTemp >= 90.0) {
        v.severity = peakTemp >= 97.0 ? "critical" : "warn";
        v.category = "Thermal";
        v.primaryValue = peakTemp;
        v.summary = localizedVerdictText(v, s);
        return v;
    }

    // Priority 4: CPU saturation
    if ((s.cpuTotal.state == SensorState::Measured && s.cpuTotal.value >= 85.0)
        || (s.psiCpuSome10.state == SensorState::Measured && s.psiCpuSome10.value >= 20.0)) {
        const ProcessBrief top = topCpuProcess(s);
        v.severity = s.cpuTotal.value >= 95.0 ? "critical" : "warn";
        v.category = "CPU";
        v.culpritName = top.name;
        v.culpritPid = top.pid;
        v.primaryValue = s.cpuTotal.value;
        v.summary = localizedVerdictText(v, s);
        return v;
    }

    // Priority 5: GPU / VRAM saturation
    if ((s.gpuUtil.state == SensorState::Measured && s.gpuUtil.value >= 90.0) || vramPct >= 92.0) {
        v.severity = (s.gpuUtil.value >= 97.0 || vramPct >= 96.0) ? "critical" : "warn";
        v.category = "GPU";
        v.primaryValue = qMax(s.gpuUtil.value, vramPct);
        v.summary = localizedVerdictText(v, s);
        return v;
    }

    v.severity = "healthy";
    v.category = "Healthy";
    v.primaryValue = s.cpuTotal.state == SensorState::Measured ? s.cpuTotal.value : 0.0;
    v.summary = localizedVerdictText(v, s);
    return v;
}

QString BlackBoxBuffer::localizedVerdictText(const BottleneckVerdict &v, const TelemetrySample &s) {
    if (v.category == "Warming")
        return QObject::tr("Collecting initial baseline sample...");

    if (v.category == "Memory") {
        const double ramPct = safePercent(s.ramUsedMb.value, s.ramTotalMb.value);
        if (!v.culpritName.isEmpty()) {
            return QObject::tr("Memory pressure at %1% (PSI %2%) · top consumer: %3")
                .arg(QString::number(ramPct, 'f', 0))
                .arg(QString::number(s.psiMemSome10.value, 'f', 1))
                .arg(v.culpritName);
        }
        return QObject::tr("Memory pressure at %1% (PSI %2%)")
            .arg(QString::number(ramPct, 'f', 0))
            .arg(QString::number(s.psiMemSome10.value, 'f', 1));
    }

    if (v.category == "Disk I/O") {
        return QObject::tr("Storage I/O bottleneck (%1% busy · PSI %2%)")
            .arg(QString::number(s.diskBusyPct.value, 'f', 0))
            .arg(QString::number(s.psiIoSome10.value, 'f', 1));
    }

    if (v.category == "Thermal") {
        return QObject::tr("Thermal ceiling reached (%1 °C)")
            .arg(QString::number(v.primaryValue, 'f', 0));
    }

    if (v.category == "CPU") {
        if (!v.culpritName.isEmpty()) {
            return QObject::tr("CPU saturated at %1% · driven by %2")
                .arg(QString::number(s.cpuTotal.value, 'f', 0))
                .arg(v.culpritName);
        }
        return QObject::tr("CPU saturated at %1%")
            .arg(QString::number(s.cpuTotal.value, 'f', 0));
    }

    if (v.category == "GPU") {
        return QObject::tr("GPU / VRAM bottleneck (%1% load)")
            .arg(QString::number(v.primaryValue, 'f', 0));
    }

    const QString cpuText = s.cpuTotal.state == SensorState::Measured
                                ? QString::number(s.cpuTotal.value, 'f', 0) + "%"
                                : QObject::tr("n/a");
    const double ramPct = (s.ramTotalMb.state == SensorState::Measured && s.ramTotalMb.value > 0.0)
                              ? safePercent(s.ramUsedMb.value, s.ramTotalMb.value)
                              : 0.0;
    const QString gpuText = s.gpuUtil.state == SensorState::Measured
                                ? QString::number(s.gpuUtil.value, 'f', 0) + "%"
                                : QObject::tr("n/a");
    return QObject::tr("Balanced · No bottleneck · CPU %1 · GPU %2 · RAM %3%")
        .arg(cpuText, gpuText, QString::number(ramPct, 'f', 0));
}

QList<SpikeEvent> BlackBoxBuffer::spikesSince(qint64 windowSec, qint64 referenceNowMs) const {
    QList<SpikeEvent> events;
    if (m_samples.isEmpty())
        return events;

    const qint64 nowMs = referenceNowMs > 0 ? referenceNowMs : m_samples.constLast().timestampMs;
    const qint64 cutoffMs = windowSec > 0 ? (nowMs - windowSec * 1000) : 0;

    SpikeEvent current;
    bool inEvent = false;

    for (int i = 0; i < m_samples.size(); ++i) {
        const TelemetrySample &s = m_samples.at(i);
        if (s.timestampMs < cutoffMs)
            continue;

        if (s.gapBefore) {
            if (inEvent) {
                events.append(current);
                inEvent = false;
            }
            SpikeEvent gap;
            gap.startMs = s.timestampMs - s.gapDurationMs;
            gap.endMs = s.timestampMs;
            gap.peakMs = s.timestampMs;
            gap.sampleIndex = i;
            gap.category = "Gap";
            gap.severity = "warn";
            gap.peakValue = static_cast<double>(s.gapDurationMs) / 1000.0;
            gap.summary = QObject::tr("Recording gap (%1 s missing)").arg(QString::number(gap.peakValue, 'f', 1));
            events.append(gap);
        }

        const BottleneckVerdict verdict = analyzeVerdict(s);
        const bool isSpike = verdict.severity == "warn" || verdict.severity == "critical";
        if (!isSpike) {
            if (inEvent) {
                events.append(current);
                inEvent = false;
            }
            continue;
        }

        if (inEvent && current.category == verdict.category && (s.timestampMs - current.endMs) <= 3000) {
            current.endMs = s.timestampMs;
            if (verdict.primaryValue > current.peakValue) {
                current.peakValue = verdict.primaryValue;
                current.peakMs = s.timestampMs;
                current.sampleIndex = i;
                current.culpritName = verdict.culpritName;
                current.summary = verdict.summary;
            }
            if (verdict.severity == "critical")
                current.severity = "critical";
        } else {
            if (inEvent)
                events.append(current);
            inEvent = true;
            current = SpikeEvent{
                s.timestampMs,
                s.timestampMs,
                s.timestampMs,
                i,
                verdict.category,
                verdict.severity,
                verdict.primaryValue,
                verdict.culpritName,
                verdict.summary,
            };
        }
    }

    if (inEvent)
        events.append(current);

    std::reverse(events.begin(), events.end());
    return events;
}

QList<CrashMarker> BlackBoxBuffer::scanRecentCoredumps(const QString &coredumpDir, qint64 sinceMs) {
    QList<CrashMarker> out;
    const QDir dir(coredumpDir);
    if (!dir.exists())
        return out;

    // systemd-coredump filename format: core.<comm>.<uid>.<bootid>.<pid>.<timestamp_usec>[.zst|.lz4|.xz]
    for (const QFileInfo &fi : dir.entryInfoList({"core.*"}, QDir::Files, QDir::Time)) {
        const QString name = fi.fileName();
        const QStringList parts = name.split('.');
        if (parts.size() < 6 || parts[0] != "core")
            continue;
        // Walk from the back because <comm> itself may contain dots.
        int endIdx = parts.size() - 1;
        if (parts[endIdx] == "zst" || parts[endIdx] == "lz4" || parts[endIdx] == "xz" || parts[endIdx] == "gz")
            --endIdx;
        if (endIdx < 5)
            continue;
        bool okTs = false, okPid = false;
        const qint64 usec = parts[endIdx].toLongLong(&okTs);
        const qint64 pid = parts[endIdx - 1].toLongLong(&okPid);
        if (!okTs || !okPid)
            continue;
        const qint64 tsMs = usec / 1000;
        if (sinceMs > 0 && tsMs < sinceMs)
            continue;
        const QString comm = parts.mid(1, endIdx - 4).join('.');
        out.append({tsMs, pid, comm, name});
        if (out.size() >= 32)
            break;
    }
    return out;
}

QVariantMap BlackBoxBuffer::diffTraces(const QList<TelemetrySample> &baseline,
                                       const QList<TelemetrySample> &comparison) {
    struct Stats {
        double avgCpu = 0, peakCpu = 0;
        double avgGpu = 0, avgRamPct = 0;
        double avgTemp = 0, peakTemp = 0;
        double avgPower = 0;
        int spikes = 0;
    };
    auto summarize = [](const QList<TelemetrySample> &list) {
        Stats st;
        if (list.isEmpty())
            return st;
        int nCpu = 0, nGpu = 0, nRam = 0, nTemp = 0, nPow = 0;
        for (const auto &s : list) {
            if (s.cpuTotal.state == SensorState::Measured) {
                st.avgCpu += s.cpuTotal.value;
                st.peakCpu = qMax(st.peakCpu, s.cpuTotal.value);
                ++nCpu;
            }
            if (s.gpuUtil.state == SensorState::Measured) {
                st.avgGpu += s.gpuUtil.value;
                ++nGpu;
            }
            if (s.ramTotalMb.state == SensorState::Measured && s.ramTotalMb.value > 0.0) {
                st.avgRamPct += safePercent(s.ramUsedMb.value, s.ramTotalMb.value);
                ++nRam;
            }
            if (s.cpuTempC.state == SensorState::Measured) {
                st.avgTemp += s.cpuTempC.value;
                st.peakTemp = qMax(st.peakTemp, s.cpuTempC.value);
                ++nTemp;
            }
            const double pw = s.cpuPowerW.state == SensorState::Measured
                                  ? s.cpuPowerW.value
                                  : (s.batteryPowerW.state == SensorState::Measured ? s.batteryPowerW.value : -1.0);
            if (pw >= 0.0) {
                st.avgPower += pw;
                ++nPow;
            }
            const auto v = analyzeVerdict(s);
            if (v.severity == "warn" || v.severity == "critical")
                ++st.spikes;
        }
        if (nCpu > 0) st.avgCpu /= nCpu;
        if (nGpu > 0) st.avgGpu /= nGpu;
        if (nRam > 0) st.avgRamPct /= nRam;
        if (nTemp > 0) st.avgTemp /= nTemp;
        if (nPow > 0) st.avgPower /= nPow;
        return st;
    };

    const Stats a = summarize(baseline);
    const Stats b = summarize(comparison);
    return {
        {"valid", !baseline.isEmpty() && !comparison.isEmpty()},
        {"baselineCount", baseline.size()},
        {"comparisonCount", comparison.size()},
        {"baselineCpuAvg", a.avgCpu},
        {"comparisonCpuAvg", b.avgCpu},
        {"deltaCpuAvg", b.avgCpu - a.avgCpu},
        {"baselineGpuAvg", a.avgGpu},
        {"comparisonGpuAvg", b.avgGpu},
        {"deltaGpuAvg", b.avgGpu - a.avgGpu},
        {"baselineRamAvg", a.avgRamPct},
        {"comparisonRamAvg", b.avgRamPct},
        {"deltaRamAvg", b.avgRamPct - a.avgRamPct},
        {"baselineTempAvg", a.avgTemp},
        {"comparisonTempAvg", b.avgTemp},
        {"deltaTempAvg", b.avgTemp - a.avgTemp},
        {"baselinePowerAvg", a.avgPower},
        {"comparisonPowerAvg", b.avgPower},
        {"deltaPowerAvg", b.avgPower - a.avgPower},
        {"baselineSpikes", a.spikes},
        {"comparisonSpikes", b.spikes},
        {"deltaSpikes", b.spikes - a.spikes},
    };
}

QVariantMap BlackBoxBuffer::hostMetadata(const TelemetrySample *sample) {
    QVariantMap meta;
    meta.insert("hostname", QHostInfo::localHostName());
    meta.insert("kernel", QSysInfo::kernelVersion());
    meta.insert("arch", QSysInfo::currentCpuArchitecture());
    meta.insert("os", QSysInfo::prettyProductName());
    if (sample) {
        meta.insert("cpuModel", sample->cpuModel);
        meta.insert("totalCores", sample->totalCoreCount);
        meta.insert("ramTotalMb", sample->ramTotalMb.value);
        meta.insert("gpuName", sample->gpuName);
    }
    return meta;
}

bool BlackBoxBuffer::exportTrace(const QString &filePath, const QList<TelemetrySample> &samples,
                                 const QVariantMap &hostMeta, QString *errorOut) {
    QJsonArray sampleArr;
    for (const auto &s : samples)
        sampleArr.append(QJsonObject::fromVariantMap(s.toMap()));

    QJsonObject root;
    root.insert("format", "vitals-trace");
    root.insert("version", 1);
    root.insert("exportedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    root.insert("sampleIntervalMs", 1000);
    root.insert("host", QJsonObject::fromVariantMap(hostMeta));
    root.insert("samples", sampleArr);

    QFileInfo info(filePath);
    if (!info.absoluteDir().exists() && !QDir().mkpath(info.absolutePath())) {
        if (errorOut)
            *errorOut = QString("Cannot create directory: %1").arg(info.absolutePath());
        return false;
    }

    QSaveFile file(filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (file.write(json) != json.size() || !file.commit()) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    return true;
}

bool BlackBoxBuffer::importTrace(const QString &filePath, QList<TelemetrySample> *samplesOut,
                                 QVariantMap *hostMetaOut, QString *errorOut) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut)
            *errorOut = QString("Invalid JSON trace: %1").arg(err.errorString());
        return false;
    }

    const QJsonObject root = doc.object();
    if (root.value("format").toString() != "vitals-trace" || root.value("version").toInt() != 1) {
        if (errorOut)
            *errorOut = "Unsupported trace format or version";
        return false;
    }

    const QJsonArray arr = root.value("samples").toArray();
    QList<TelemetrySample> parsed;
    parsed.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        if (v.isObject())
            parsed.append(TelemetrySample::fromMap(v.toObject().toVariantMap()));
    }

    if (samplesOut)
        *samplesOut = std::move(parsed);
    if (hostMetaOut)
        *hostMetaOut = root.value("host").toObject().toVariantMap();
    return true;
}

QString VitalsDaemonServer::defaultSocketPath() {
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty())
        return runtime + "/vitalsd.sock";
    return QDir::tempPath() + QString("/vitalsd-%1.sock").arg(QString::number(qEnvironmentVariableIntValue("UID")));
}

VitalsDaemonServer::VitalsDaemonServer(const QString &socketPath, TelemetryPaths paths,
                                       int sampleIntervalMs, QObject *parent)
    : QObject(parent),
      m_socketPath(socketPath.isEmpty() ? defaultSocketPath() : socketPath),
      m_intervalMs(qMax(100, sampleIntervalMs)),
      m_collector(std::move(paths)) {
    connect(&m_server, &QLocalServer::newConnection, this, &VitalsDaemonServer::handleConnection);
    connect(&m_timer, &QTimer::timeout, this, &VitalsDaemonServer::collectNow);
}

VitalsDaemonServer::~VitalsDaemonServer() {
    stop();
}

bool VitalsDaemonServer::start(QString *errorOut) {
    if (QFileInfo::exists(m_socketPath)) {
        // Probe whether another daemon already owns this socket before replacing it.
        QLocalSocket probe;
        probe.connectToServer(m_socketPath);
        if (probe.waitForConnected(200)) {
            if (errorOut)
                *errorOut = QString("Another vitals daemon is already listening on %1").arg(m_socketPath);
            return false;
        }
        QLocalServer::removeServer(m_socketPath);
    }

    QFileInfo sockInfo(m_socketPath);
    if (!sockInfo.absoluteDir().exists())
        QDir().mkpath(sockInfo.absolutePath());

    if (!m_server.listen(m_socketPath)) {
        if (errorOut)
            *errorOut = m_server.errorString();
        return false;
    }

    m_uptime.start();
    collectNow();
    m_timer.start(m_intervalMs);
    return true;
}

void VitalsDaemonServer::stop() {
    m_timer.stop();
    for (auto *s : m_subscribers)
        s->close();
    m_subscribers.clear();
    if (m_server.isListening())
        m_server.close();
}

void VitalsDaemonServer::collectNow() {
    TelemetrySample s = m_collector.sample();
    m_buffer.append(s, m_intervalMs);
    const TelemetrySample stored = m_buffer.latest();
    broadcastTick(stored);
}

void VitalsDaemonServer::handleConnection() {
    while (QLocalSocket *client = m_server.nextPendingConnection()) {
        connect(client, &QLocalSocket::readyRead, this, [this, client] {
            while (client->canReadLine())
                processClientLine(client, client->readLine().trimmed());
        });
        connect(client, &QLocalSocket::disconnected, this, [this, client] {
            m_subscribers.removeAll(client);
            client->deleteLater();
        });
    }
}

void VitalsDaemonServer::processClientLine(QLocalSocket *client, const QByteArray &line) {
    if (line.isEmpty())
        return;
    const QString cmd = QString::fromUtf8(line);

    if (cmd == "PING") {
        client->write("{\"type\":\"ok\"}\n");
        client->flush();
        return;
    }

    if (cmd == "HISTORY") {
        QJsonArray arr;
        for (const auto &s : m_buffer.samples())
            arr.append(QJsonObject::fromVariantMap(s.toMap()));
        QJsonObject resp;
        resp.insert("type", "history");
        resp.insert("daemonPid", QCoreApplication::applicationPid());
        resp.insert("uptimeSec", static_cast<qint64>(m_uptime.elapsed() / 1000));
        resp.insert("samples", arr);
        client->write(QJsonDocument(resp).toJson(QJsonDocument::Compact) + "\n");
        client->flush();
        return;
    }

    if (cmd == "SUBSCRIBE") {
        if (!m_subscribers.contains(client))
            m_subscribers.append(client);
        client->write("{\"type\":\"subscribed\"}\n");
        client->flush();
        return;
    }

    if (cmd == "SNAPSHOT") {
        const TelemetrySample latest = m_buffer.latest();
        const BottleneckVerdict verdict = BlackBoxBuffer::analyzeVerdict(latest);
        QJsonObject resp;
        resp.insert("type", "snapshot");
        resp.insert("daemonActive", true);
        resp.insert("daemonPid", QCoreApplication::applicationPid());
        resp.insert("uptimeSec", static_cast<qint64>(m_uptime.elapsed() / 1000));
        resp.insert("sample", QJsonObject::fromVariantMap(latest.toMap()));
        resp.insert("verdict", QJsonObject::fromVariantMap(verdict.toMap()));
        resp.insert("host", QJsonObject::fromVariantMap(BlackBoxBuffer::hostMetadata(&latest)));
        client->write(QJsonDocument(resp).toJson(QJsonDocument::Compact) + "\n");
        client->flush();
        return;
    }

    if (cmd.startsWith("SPIKES")) {
        bool ok = false;
        const qint64 windowSec = cmd.section(' ', 1, 1).toLongLong(&ok);
        const auto events = m_buffer.spikesSince(ok && windowSec > 0 ? windowSec : 600);
        QJsonArray arr;
        for (const auto &e : events)
            arr.append(QJsonObject::fromVariantMap(e.toMap()));
        QJsonObject resp;
        resp.insert("type", "spikes");
        resp.insert("daemonActive", true);
        resp.insert("sinceSec", ok && windowSec > 0 ? windowSec : 600);
        resp.insert("spikes", arr);
        client->write(QJsonDocument(resp).toJson(QJsonDocument::Compact) + "\n");
        client->flush();
        return;
    }
}

void VitalsDaemonServer::broadcastTick(const TelemetrySample &sample) {
    if (m_subscribers.isEmpty())
        return;
    QJsonObject msg;
    msg.insert("type", "tick");
    msg.insert("sample", QJsonObject::fromVariantMap(sample.toMap()));
    const QByteArray payload = QJsonDocument(msg).toJson(QJsonDocument::Compact) + "\n";
    for (QLocalSocket *sub : m_subscribers) {
        if (sub->state() == QLocalSocket::ConnectedState) {
            sub->write(payload);
            sub->flush();
        }
    }
}
