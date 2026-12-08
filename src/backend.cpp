#include "backend.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QThreadPool>
#include <QWindow>
#include <algorithm>
#include <signal.h>

namespace {

struct SystemdUnitRow {
    QString unit;
    QString description;
    QString loadState;
    QString activeState;
    QString subState;
    QString following;
    QDBusObjectPath unitPath;
    uint jobId = 0;
    QString jobType;
    QDBusObjectPath jobPath;
};

const QDBusArgument &operator>>(const QDBusArgument &arg, SystemdUnitRow &row) {
    arg.beginStructure();
    arg >> row.unit >> row.description >> row.loadState >> row.activeState >> row.subState
        >> row.following >> row.unitPath >> row.jobId >> row.jobType >> row.jobPath;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const SystemdUnitRow &row) {
    arg.beginStructure();
    arg << row.unit << row.description << row.loadState << row.activeState << row.subState
        << row.following << row.unitPath << row.jobId << row.jobType << row.jobPath;
    arg.endStructure();
    return arg;
}

void registerSystemdTypes() {
    static bool registered = false;
    if (registered)
        return;
    registered = true;
    qDBusRegisterMetaType<SystemdUnitRow>();
    qDBusRegisterMetaType<QList<SystemdUnitRow>>();
}

double safePct(double part, double total) {
    return total > 0.0 ? qBound(0.0, (part / total) * 100.0, 100.0) : 0.0;
}

} // namespace

Q_DECLARE_METATYPE(SystemdUnitRow)

TelemetryWorker::TelemetryWorker(TelemetryPaths paths, QString procRoot, QObject *parent)
    : QObject(parent),
      m_telemetry(std::move(paths)),
      m_workloads(std::move(procRoot)) {}

void TelemetryWorker::collectTelemetry(bool selfMonitorEnabled) {
    m_telemetry.setSelfMonitorEnabled(selfMonitorEnabled);
    emit telemetryReady(m_telemetry.sample());
}

void TelemetryWorker::collectWorkloads(int logicalCores) {
    const auto snap = m_workloads.collect(logicalCores);
    emit workloadsReady(snap.processes, snap.apps);
}

Backend::Backend(Theme *theme, Settings *settings, FilePicker *filePicker, BackendOptions options, QObject *parent)
    : QObject(parent),
      m_theme(theme),
      m_settings(settings),
      m_filePicker(filePicker),
      m_options(std::move(options)),
      m_workloadHelper(m_options.procRoot) {
    registerSystemdTypes();
    qRegisterMetaType<TelemetrySample>("TelemetrySample");
    qRegisterMetaType<QList<WorkloadProcess>>("QList<WorkloadProcess>");
    qRegisterMetaType<QList<WorkloadApp>>("QList<WorkloadApp>");

    if (m_options.socketPath.isEmpty())
        m_options.socketPath = VitalsDaemonServer::defaultSocketPath();

    if (m_settings) {
        m_liveBuffer.setCapacity(m_settings->retentionMinutes() * 60);
    }

    if (m_theme && m_settings) {
        m_theme->setThemeId(m_settings->themeId());
        m_theme->setMeterStyle(m_settings->meterStyle());
        connect(m_theme, &Theme::changed, this, [this] {
            m_settings->setThemeId(m_theme->themeId());
        });
        connect(m_theme, &Theme::meterStyleChanged, this, [this] {
            m_settings->setMeterStyle(m_theme->meterStyle());
        });
        connect(m_settings, &Settings::preferencesChanged, this, [this] {
            m_theme->setThemeId(m_settings->themeId());
            m_theme->setMeterStyle(m_settings->meterStyle());
            m_liveBuffer.setCapacity(m_settings->retentionMinutes() * 60);
            emit dataChanged();
        });
        connect(m_settings, &Settings::daemonChanged, this, [this] {
            if (m_settings->daemonServiceEnabled() && !m_daemonConnected)
                QTimer::singleShot(300, this, &Backend::connectToDaemon);
        });
    }

    if (m_options.enableBackgroundTimers) {
        m_worker = new TelemetryWorker(m_options.telemetryPaths, m_options.procRoot);
        m_worker->moveToThread(&m_workerThread);
        connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);

        connect(this, &Backend::requestCollectTelemetry, m_worker, &TelemetryWorker::collectTelemetry);
        connect(this, &Backend::requestCollectWorkloads, m_worker, &TelemetryWorker::collectWorkloads);
        connect(m_worker, &TelemetryWorker::telemetryReady, this, [this](const TelemetrySample &sample) {
            if (!m_paused && !m_daemonConnected) {
                m_liveBuffer.append(sample, 1000);
                if (!m_replayMode)
                    emit dataChanged();
            }
        });
        connect(m_worker, &TelemetryWorker::workloadsReady, this,
                [this](const QList<WorkloadProcess> &procs, const QList<WorkloadApp> &apps) {
                    m_processes = procs;
                    m_apps = apps;
                    emit workloadsChanged();
                    if (m_drawerOpen && (m_selectedKind == "process" || m_selectedKind == "app"))
                        refreshSelectedDetail();
                });

        m_workerThread.start();

        connect(&m_daemonSocket, &QLocalSocket::connected, this, [this] {
            m_daemonConnected = true;
            m_daemonSocket.write("HISTORY\nSUBSCRIBE\n");
            m_daemonSocket.flush();
            emit playbackChanged();
        });
        connect(&m_daemonSocket, &QLocalSocket::readyRead, this, [this] {
            while (m_daemonSocket.canReadLine())
                handleDaemonMessage(m_daemonSocket.readLine().trimmed());
        });
        connect(&m_daemonSocket, &QLocalSocket::disconnected, this, [this] {
            if (m_daemonConnected) {
                m_daemonConnected = false;
                emit playbackChanged();
            }
        });
        connect(&m_daemonSocket, &QLocalSocket::errorOccurred, this, [this] {
            if (m_daemonConnected) {
                m_daemonConnected = false;
                emit playbackChanged();
            }
        });

        connectToDaemon();

        const bool selfMon = m_settings ? m_settings->selfMonitorEnabled() : true;
        emit requestCollectTelemetry(selfMon);
        QTimer::singleShot(250, this, [this] {
            if (!m_daemonConnected && !m_paused) {
                const bool sm = m_settings ? m_settings->selfMonitorEnabled() : true;
                emit requestCollectTelemetry(sm);
            }
        });

        m_sampleTimer.setInterval(1000);
        connect(&m_sampleTimer, &QTimer::timeout, this, [this] {
            if (!m_paused && !m_daemonConnected) {
                const bool sm = m_settings ? m_settings->selfMonitorEnabled() : true;
                emit requestCollectTelemetry(sm);
            }
        });
        m_sampleTimer.start();

        m_workloadTimer.setInterval(2000);
        connect(&m_workloadTimer, &QTimer::timeout, this, [this] {
            if (m_workspace == 2 || m_processes.isEmpty())
                refreshWorkloadsNow();
        });
        m_workloadTimer.start();

        m_daemonRetryTimer.setInterval(10000);
        connect(&m_daemonRetryTimer, &QTimer::timeout, this, [this] {
            if (!m_daemonConnected && QFileInfo::exists(m_options.socketPath))
                connectToDaemon();
        });
        m_daemonRetryTimer.start();

        refreshWorkloadsNow();
        refreshCoredumps();
    }
}

Backend::~Backend() {
    m_cancelScan.store(true);
    m_cancelProbe.store(true);
    m_sampleTimer.stop();
    m_workloadTimer.stop();
    m_daemonRetryTimer.stop();
    m_daemonSocket.disconnect();
    m_daemonSocket.abort();
    if (m_workerThread.isRunning()) {
        m_workerThread.quit();
        m_workerThread.wait(2000);
    }
}

void Backend::connectToDaemon() {
    if (!QFileInfo::exists(m_options.socketPath))
        return;
    if (m_daemonSocket.state() != QLocalSocket::UnconnectedState)
        return;
    m_daemonSocket.connectToServer(m_options.socketPath);
}

void Backend::handleDaemonMessage(const QByteArray &line) {
    if (line.isEmpty())
        return;
    const QJsonObject obj = QJsonDocument::fromJson(line).object();
    const QString type = obj.value("type").toString();
    if (type == "history") {
        QList<TelemetrySample> list;
        const QJsonArray arr = obj.value("samples").toArray();
        list.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            if (v.isObject())
                list.append(TelemetrySample::fromMap(v.toObject().toVariantMap()));
        }
        if (!list.isEmpty()) {
            m_liveBuffer.setSamples(list);
            if (!m_replayMode)
                emit dataChanged();
        }
    } else if (type == "tick") {
        if (!m_paused && obj.value("sample").isObject()) {
            m_liveBuffer.append(TelemetrySample::fromMap(obj.value("sample").toObject().toVariantMap()), 1000);
            if (!m_replayMode)
                emit dataChanged();
        }
    }
}

const BlackBoxBuffer &Backend::activeBuffer() const {
    return m_replayMode ? m_replayBuffer : m_liveBuffer;
}

TelemetrySample Backend::activeSample() const {
    const BlackBoxBuffer &buf = activeBuffer();
    if (buf.isEmpty())
        return {};
    if (m_scrubIndex >= 0 && m_scrubIndex < buf.count())
        return buf.sampleAt(m_scrubIndex);
    return buf.latest();
}

void Backend::setWorkspace(int ws) {
    const int clamped = qBound(0, ws, 4);
    if (m_workspace == clamped)
        return;
    m_workspace = clamped;
    emit workspaceChanged();
    if (m_workspace == 1)
        refreshCoredumps();
    else if (m_workspace == 2)
        refreshWorkloadsNow();
    else if (m_workspace == 3 && !m_footprintLoaded)
        refreshFootprint();
}

void Backend::setFocusedCard(const QString &cardId) {
    const QStringList valid{"", "cpu", "gpu", "memory", "disk", "network", "power"};
    const QString norm = valid.contains(cardId) ? cardId : QString();
    if (m_focusedCard == norm)
        return;
    m_focusedCard = norm;
    if (!m_focusedCard.isEmpty() && m_workspace != 0)
        m_workspace = 0;
    emit workspaceChanged();
}

void Backend::exitFocus() {
    setFocusedCard({});
}

int Backend::sampleCount() const {
    return activeBuffer().count();
}

QString Backend::historyWindowText() const {
    const BlackBoxBuffer &buf = activeBuffer();
    const int capMin = qMax(1, buf.capacity() / 60);
    if (buf.isEmpty())
        return tr("0s / %1m").arg(capMin);
    const int count = buf.count();
    const int mins = count / 60;
    const int secs = count % 60;
    const QString dur = mins > 0 ? QString("%1m %2s").arg(mins).arg(secs, 2, 10, QChar('0'))
                                 : QString("%1s").arg(secs);
    return m_replayMode ? tr("Replay · %1").arg(dur) : tr("%1 / %2m").arg(dur).arg(capMin);
}

QString Backend::selectedTimestampText() const {
    const TelemetrySample s = activeSample();
    if (s.timestampMs <= 0)
        return "--:--:--";
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(s.timestampMs);
    return dt.time().toString("HH:mm:ss");
}

QString Backend::selectedRelativeText() const {
    const BlackBoxBuffer &buf = activeBuffer();
    if (buf.isEmpty())
        return tr("Warming up");
    if (m_paused && m_scrubIndex < 0 && !m_replayMode)
        return tr("Paused");
    if (m_scrubIndex < 0 || m_scrubIndex >= buf.count() - 1)
        return m_replayMode ? tr("End of trace") : tr("Live");
    const qint64 latestMs = buf.latest().timestampMs;
    const qint64 curMs = buf.sampleAt(m_scrubIndex).timestampMs;
    const qint64 secAgo = qMax<qint64>(1, (latestMs - curMs) / 1000);
    if (secAgo >= 60)
        return QString("-%1m %2s").arg(secAgo / 60).arg(secAgo % 60, 2, 10, QChar('0'));
    return QString("-%1s").arg(secAgo);
}

QVariantMap Backend::verdict() const {
    const TelemetrySample s = activeSample();
    BottleneckVerdict v = BlackBoxBuffer::analyzeVerdict(s);
    if (m_paused && !m_replayMode && m_scrubIndex < 0) {
        v.severity = "paused";
        v.summary = tr("Sampling paused · press Space to resume (%1)").arg(v.summary);
    } else if (m_replayMode) {
        v.severity = (v.severity == "critical" || v.severity == "warn") ? v.severity : "replay";
    }
    return v.toMap();
}

QVariantMap Backend::currentSample() const {
    return activeSample().toMap();
}

QVariantList Backend::timelineSeries() const {
    const BlackBoxBuffer &buf = activeBuffer();
    const auto &samples = buf.samples();
    QVariantList list;
    list.reserve(samples.size());

    for (const auto &s : samples) {
        const double ramPct = (s.ramTotalMb.state == SensorState::Measured)
                                  ? safePct(s.ramUsedMb.value, s.ramTotalMb.value)
                                  : -1.0;
        const double cpuPct = (s.cpuTotal.state == SensorState::Measured) ? s.cpuTotal.value : -1.0;
        const double gpuPct = (s.gpuUtil.state == SensorState::Measured) ? s.gpuUtil.value : -1.0;
        const double diskBusy = (s.diskBusyPct.state == SensorState::Measured) ? s.diskBusyPct.value : -1.0;
        const double netTotal = (s.netRxMbps.state == SensorState::Measured && s.netTxMbps.state == SensorState::Measured)
                                    ? (s.netRxMbps.value + s.netTxMbps.value)
                                    : -1.0;
        const double powerW = (s.cpuPowerW.state == SensorState::Measured) ? s.cpuPowerW.value
                              : (s.batteryPowerW.state == SensorState::Measured ? s.batteryPowerW.value : -1.0);
        const BottleneckVerdict v = BlackBoxBuffer::analyzeVerdict(s);

        bool hasCrash = false;
        for (const auto &cr : m_crashes) {
            if (qAbs(cr.timestampMs - s.timestampMs) <= 1500) {
                hasCrash = true;
                break;
            }
        }

        list.append(QVariantMap{
            {"t", s.timestampMs},
            {"cpu", cpuPct},
            {"gpu", gpuPct},
            {"mem", ramPct},
            {"disk", diskBusy},
            {"diskRead", s.diskReadMbps.state == SensorState::Measured ? s.diskReadMbps.value : -1.0},
            {"diskWrite", s.diskWriteMbps.state == SensorState::Measured ? s.diskWriteMbps.value : -1.0},
            {"net", netTotal},
            {"netRx", s.netRxMbps.state == SensorState::Measured ? s.netRxMbps.value : -1.0},
            {"netTx", s.netTxMbps.state == SensorState::Measured ? s.netTxMbps.value : -1.0},
            {"power", powerW},
            {"temp", s.cpuTempC.state == SensorState::Measured ? s.cpuTempC.value : -1.0},
            {"psi", qMax(s.psiCpuSome10.value, qMax(s.psiMemSome10.value, s.psiIoSome10.value))},
            {"gap", s.gapBefore},
            {"crash", hasCrash},
            {"spikeSeverity", hasCrash ? QString("critical") : v.severity},
        });
    }
    return list;
}

QVariantList Backend::spikes() const {
    const auto events = activeBuffer().spikesSince(0);
    QVariantList list;
    list.reserve(events.size());
    for (const auto &e : events) {
        QVariantMap m = e.toMap();
        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(e.peakMs);
        m.insert("timeText", dt.time().toString("HH:mm:ss"));
        list.append(m);
    }
    return list;
}

QVariantList Backend::crashMarkers() const {
    QVariantList list;
    list.reserve(m_crashes.size());
    for (const auto &c : m_crashes) {
        QVariantMap m = c.toMap();
        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(c.timestampMs);
        m.insert("timeText", dt.toString("MM-dd HH:mm:ss"));
        list.append(m);
    }
    return list;
}

void Backend::refreshCoredumps() {
    m_crashes = BlackBoxBuffer::scanRecentCoredumps(m_options.coredumpDir, 0);
    emit dataChanged();
}

void Backend::togglePaused() {
    if (m_replayMode) {
        exitReplayMode();
        return;
    }
    m_paused = !m_paused;
    emit playbackChanged();
    emit dataChanged();
}

void Backend::scrubTo(int index) {
    const int n = activeBuffer().count();
    if (n <= 0)
        return;
    if (index < 0 || (!m_replayMode && index >= n - 1)) {
        m_scrubIndex = -1;
    } else {
        m_scrubIndex = qBound(0, index, n - 1);
    }
    emit playbackChanged();
    emit dataChanged();
}

void Backend::scrubStep(int delta) {
    const int n = activeBuffer().count();
    if (n <= 0)
        return;
    int base = (m_scrubIndex < 0) ? (n - 1) : m_scrubIndex;
    scrubTo(base + delta);
}

void Backend::jumpToLive() {
    if (m_replayMode) {
        exitReplayMode();
        return;
    }
    m_paused = false;
    m_scrubIndex = -1;
    emit playbackChanged();
    emit dataChanged();
}

void Backend::exitReplayMode() {
    if (!m_replayMode)
        return;
    m_replayMode = false;
    m_replayFileName.clear();
    m_replayBuffer.clear();
    m_scrubIndex = -1;
    emit playbackChanged();
    emit dataChanged();
}

void Backend::clearStatus() {
    if (m_statusBanner.isEmpty())
        return;
    m_statusBanner.clear();
    m_statusIsError = false;
    emit statusChanged();
}

void Backend::setStatus(const QString &msg, bool isError) {
    m_statusBanner = msg;
    m_statusIsError = isError;
    emit statusChanged();
}

void Backend::exportTrace(QWindow *window) {
    if (!m_filePicker) {
        setStatus(tr("File picker is unavailable"), true);
        return;
    }
    const QString suggested = QString("vitals-%1.vitals.json")
                                  .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
    m_filePicker->saveFile(window, tr("Export Vitals Trace"), suggested,
                           tr("Vitals Trace (*.vitals.json)"), {"*.vitals.json"},
                           [this](const QString &path, const QString &error) {
                               if (!error.isEmpty()) {
                                   setStatus(error, true);
                                   return;
                               }
                               if (path.isEmpty())
                                   return;
                               saveTraceFile(path);
                           });
}

void Backend::importTrace(QWindow *window) {
    if (!m_filePicker) {
        setStatus(tr("File picker is unavailable"), true);
        return;
    }
    m_filePicker->openFile(window, tr("Import Vitals Trace"),
                           tr("Vitals Trace (*.vitals.json)"), {"*.vitals.json"},
                           [this](const QString &path, const QString &error) {
                               if (!error.isEmpty()) {
                                   setStatus(error, true);
                                   return;
                               }
                               if (path.isEmpty())
                                   return;
                               loadTraceFile(path);
                           });
}

void Backend::compareTraceWindows() {
    const auto &samples = activeBuffer().samples();
    if (samples.size() < 4) {
        setStatus(tr("Need at least 4 recorded samples to diff time windows"), true);
        return;
    }
    const int mid = samples.size() / 2;
    m_traceDiff = BlackBoxBuffer::diffTraces(samples.mid(0, mid), samples.mid(mid));
    m_traceDiffLabel = tr("First half (%1s) vs. Second half (%2s)").arg(mid).arg(samples.size() - mid);
    emit traceDiffChanged();
}

void Backend::compareWithTraceFile(QWindow *window) {
    if (!m_filePicker) {
        setStatus(tr("File picker is unavailable"), true);
        return;
    }
    m_filePicker->openFile(window, tr("Compare Against Baseline Trace"),
                           tr("Vitals Trace (*.vitals.json)"), {"*.vitals.json"},
                           [this](const QString &path, const QString &error) {
                               if (!error.isEmpty()) {
                                   setStatus(error, true);
                                   return;
                               }
                               if (path.isEmpty())
                                   return;
                               QList<TelemetrySample> baseline;
                               QString err;
                               if (!BlackBoxBuffer::importTrace(path, &baseline, nullptr, &err)) {
                                   setStatus(tr("Import failed: %1").arg(err), true);
                                   return;
                               }
                               m_traceDiff = BlackBoxBuffer::diffTraces(baseline, activeBuffer().samples());
                               m_traceDiffLabel = tr("%1 vs. Active Buffer").arg(QFileInfo(path).fileName());
                               emit traceDiffChanged();
                           });
}

void Backend::clearTraceDiff() {
    m_traceDiff.clear();
    m_traceDiffLabel.clear();
    emit traceDiffChanged();
}

bool Backend::saveTraceFile(const QString &path) {
    const TelemetrySample cur = activeSample();
    const QVariantMap host = m_replayMode && !m_replayHostMeta.isEmpty()
                                 ? m_replayHostMeta
                                 : BlackBoxBuffer::hostMetadata(cur.timestampMs > 0 ? &cur : nullptr);
    QString err;
    if (!BlackBoxBuffer::exportTrace(path, activeBuffer().samples(), host, &err)) {
        setStatus(tr("Export failed: %1").arg(err), true);
        return false;
    }
    setStatus(tr("Exported trace to %1").arg(QFileInfo(path).fileName()), false);
    return true;
}

bool Backend::loadTraceFile(const QString &path) {
    QList<TelemetrySample> samples;
    QVariantMap hostMeta;
    QString err;
    if (!BlackBoxBuffer::importTrace(path, &samples, &hostMeta, &err)) {
        setStatus(tr("Import failed: %1").arg(err), true);
        return false;
    }
    if (samples.isEmpty()) {
        setStatus(tr("Trace file contains no samples"), true);
        return false;
    }
    m_replayBuffer.setSamples(samples);
    m_replayHostMeta = hostMeta;
    m_replayMode = true;
    m_replayFileName = QFileInfo(path).fileName();
    m_scrubIndex = qMax(0, m_replayBuffer.count() - 1);
    setStatus(tr("Loaded %1 (%2 samples)").arg(m_replayFileName).arg(samples.size()), false);
    emit playbackChanged();
    emit dataChanged();
    return true;
}

void Backend::setWorkloadFilter(const QString &filter) {
    const QString norm = (filter == "processes" || filter == "services") ? filter : "apps";
    if (m_workloadFilter == norm)
        return;
    m_workloadFilter = norm;
    emit workloadsChanged();
    if (norm == "services")
        refreshServicesAsync();
}

void Backend::setWorkloadSearch(const QString &search) {
    if (m_workloadSearch == search)
        return;
    m_workloadSearch = search;
    emit workloadsChanged();
}

void Backend::setWorkloadSort(const QString &sort) {
    const QString norm = (sort == "ram" || sort == "pid" || sort == "name") ? sort : "cpu";
    if (m_workloadSort == norm)
        return;
    m_workloadSort = norm;
    emit workloadsChanged();
}

QVariantList Backend::workloadRows() const {
    const QString needle = m_workloadSearch.trimmed().toLower();
    QVariantList rows;

    if (m_workloadFilter == "apps") {
        QList<WorkloadApp> filtered;
        for (const auto &a : m_apps) {
            if (!needle.isEmpty() && !a.name.toLower().contains(needle)
                && !a.cgroup.toLower().contains(needle))
                continue;
            filtered.append(a);
        }
        std::sort(filtered.begin(), filtered.end(), [this](const WorkloadApp &a, const WorkloadApp &b) {
            if (m_workloadSort == "ram") return a.rssMb > b.rssMb;
            if (m_workloadSort == "pid") return a.leadPid < b.leadPid;
            if (m_workloadSort == "name") return a.name.toLower() < b.name.toLower();
            if (a.cpuPct != b.cpuPct) return a.cpuPct > b.cpuPct;
            return a.rssMb > b.rssMb;
        });
        for (const auto &a : filtered)
            rows.append(a.toMap());
        return rows;
    }

    if (m_workloadFilter == "services") {
        QList<WorkloadService> all = m_userServices + m_systemServices;
        QList<WorkloadService> filtered;
        for (const auto &s : all) {
            if (!needle.isEmpty() && !s.unit.toLower().contains(needle)
                && !s.description.toLower().contains(needle)
                && !s.activeState.toLower().contains(needle))
                continue;
            filtered.append(s);
        }
        std::sort(filtered.begin(), filtered.end(), [](const WorkloadService &a, const WorkloadService &b) {
            if (a.scope != b.scope) return a.scope == "user";
            if (a.activeState != b.activeState) return a.activeState == "active";
            return a.unit < b.unit;
        });
        for (const auto &s : filtered)
            rows.append(s.toMap());
        return rows;
    }

    QList<WorkloadProcess> filtered;
    for (const auto &p : m_processes) {
        if (!needle.isEmpty() && !p.name.toLower().contains(needle)
            && !p.cmdline.toLower().contains(needle)
            && !QString::number(p.pid).contains(needle)
            && !p.user.toLower().contains(needle))
            continue;
        filtered.append(p);
    }
    std::sort(filtered.begin(), filtered.end(), [this](const WorkloadProcess &a, const WorkloadProcess &b) {
        if (m_workloadSort == "ram") return a.rssMb > b.rssMb;
        if (m_workloadSort == "pid") return a.pid < b.pid;
        if (m_workloadSort == "name") return a.name.toLower() < b.name.toLower();
        if (a.cpuPct != b.cpuPct) return a.cpuPct > b.cpuPct;
        return a.rssMb > b.rssMb;
    });
    const int limit = qMin<int>(filtered.size(), 250);
    rows.reserve(limit);
    for (int i = 0; i < limit; ++i)
        rows.append(filtered.at(i).toMap());
    return rows;
}

void Backend::selectWorkload(const QString &kind, qint64 pid, quint64 starttime,
                             const QString &unit, const QString &scope) {
    m_selectedKind = kind;
    m_selectedPid = pid;
    m_selectedStarttime = starttime;
    m_selectedUnit = unit;
    m_selectedServiceScope = scope;
    m_drawerOpen = true;
    refreshSelectedDetail();
}

void Backend::closeDrawer() {
    if (!m_drawerOpen)
        return;
    m_drawerOpen = false;
    emit selectionChanged();
}

void Backend::refreshSelectedDetail() {
    if (!m_drawerOpen)
        return;
    if (m_selectedKind == "service") {
        QVariantMap map;
        for (const auto &s : m_userServices + m_systemServices) {
            if (s.unit == m_selectedUnit && s.scope == m_selectedServiceScope) {
                map = s.toMap();
                break;
            }
        }
        map.insert("valid", !map.isEmpty());
        m_selectedDetail = map;
        emit selectionChanged();
        return;
    }

    if (m_selectedPid > 0) {
        const ProcessDetail d = m_workloadHelper.inspectProcess(m_selectedPid, m_selectedStarttime);
        m_selectedDetail = d.toMap();
        emit selectionChanged();
    }
}

void Backend::signalSelectedProcess(const QString &signalName) {
    if (m_selectedPid <= 0)
        return;
    int sig = SIGTERM;
    if (signalName == "SIGKILL") sig = SIGKILL;
    else if (signalName == "SIGSTOP") sig = SIGSTOP;
    else if (signalName == "SIGCONT") sig = SIGCONT;

    const SignalResult res = m_workloadHelper.sendSafeSignal(m_selectedPid, m_selectedStarttime, sig);
    setStatus(res.message, !res.ok);
    if (res.ok)
        refreshWorkloadsNow();
}

void Backend::controlSelectedService(const QString &action) {
    if (m_selectedKind != "service" || m_selectedUnit.isEmpty())
        return;
    QString method;
    if (action == "start") method = "StartUnit";
    else if (action == "stop") method = "StopUnit";
    else if (action == "restart") method = "RestartUnit";
    else return;

    QDBusConnection bus = (m_selectedServiceScope == "system")
                              ? QDBusConnection::systemBus()
                              : QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        setStatus(tr("D-Bus unavailable for %1 service").arg(m_selectedServiceScope), true);
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall("org.freedesktop.systemd1", "/org/freedesktop/systemd1",
                                                      "org.freedesktop.systemd1.Manager", method);
    msg << m_selectedUnit << QString("replace");
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, action] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply(*watcher);
        if (reply.isError()) {
            setStatus(reply.error().message(), true);
        } else {
            setStatus(tr("Sent %1 to %2").arg(action, m_selectedUnit), false);
            QTimer::singleShot(350, this, &Backend::refreshServicesAsync);
        }
    });
}

void Backend::refreshWorkloadsNow() {
    if (m_options.enableBackgroundTimers) {
        const TelemetrySample s = activeSample();
        emit requestCollectWorkloads(qMax(1, s.totalCoreCount));
        refreshServicesAsync();
    }
}

void Backend::refreshServicesAsync() {
    auto queryBus = [this](QDBusConnection bus, const QString &scope) {
        if (!bus.isConnected())
            return;
        QDBusMessage msg = QDBusMessage::createMethodCall("org.freedesktop.systemd1", "/org/freedesktop/systemd1",
                                                          "org.freedesktop.systemd1.Manager", "ListUnits");
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, scope] {
            watcher->deleteLater();
            QDBusPendingReply<QList<SystemdUnitRow>> reply(*watcher);
            if (reply.isError())
                return;
            QList<WorkloadService> parsed;
            for (const auto &row : reply.value()) {
                if (!row.unit.endsWith(".service"))
                    continue;
                WorkloadService ws;
                ws.unit = row.unit;
                ws.description = row.description;
                ws.loadState = row.loadState;
                ws.activeState = row.activeState;
                ws.subState = row.subState;
                ws.scope = scope;
                parsed.append(ws);
            }
            if (scope == "user")
                m_userServices = std::move(parsed);
            else
                m_systemServices = std::move(parsed);
            if (m_workloadFilter == "services") {
                emit workloadsChanged();
                if (m_drawerOpen && m_selectedKind == "service")
                    refreshSelectedDetail();
            }
        });
    };

    queryBus(QDBusConnection::sessionBus(), "user");
    queryBus(QDBusConnection::systemBus(), "system");
}

// Workspace 4: Hardware & Footprint
void Backend::setFootprintTab(const QString &tab) {
    const QStringList valid{"treemap", "storage", "connections", "packages"};
    const QString norm = valid.contains(tab) ? tab : "treemap";
    if (m_footprintTab == norm)
        return;
    m_footprintTab = norm;
    emit footprintChanged();
}

void Backend::setFootprintSearch(const QString &search) {
    if (m_footprintSearch == search)
        return;
    m_footprintSearch = search;
    emit footprintChanged();
}

QVariantList Backend::storageHealth() const {
    QVariantList list;
    for (const auto &e : m_storageHealth)
        list.append(e.toMap());
    return list;
}

QVariantList Backend::networkConnections() const {
    const QString needle = m_footprintSearch.trimmed().toLower();
    QVariantList list;
    for (const auto &c : m_connections) {
        if (!needle.isEmpty() && !c.processName.toLower().contains(needle)
            && !c.localAddress.toLower().contains(needle)
            && !c.remoteAddress.toLower().contains(needle)
            && !QString::number(c.localPort).contains(needle)
            && !c.state.toLower().contains(needle)) {
            continue;
        }
        list.append(c.toMap());
    }
    return list;
}

QVariantList Backend::packages() const {
    const QString needle = m_footprintSearch.trimmed().toLower();
    QVariantList list;
    for (const auto &p : m_packages) {
        if (!needle.isEmpty() && !p.name.toLower().contains(needle)
            && !p.description.toLower().contains(needle)) {
            continue;
        }
        list.append(p.toMap());
    }
    return list;
}

void Backend::scanTreemapPath(const QString &path) {
    const QString target = path.isEmpty() ? QDir::homePath() : path;
    m_cancelScan.store(false);
    m_treemapBusy = true;
    emit footprintChanged();

    QPointer<Backend> self(this);
    QThreadPool::globalInstance()->start([self, target] {
        if (!self)
            return;
        const TreemapResult res = FootprintCollector::scanDirectory(target, &self->m_cancelScan);
        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, res] {
            if (!self)
                return;
            self->m_treemap = res;
            self->m_treemapBusy = false;
            emit self->footprintChanged();
        }, Qt::QueuedConnection);
    });
}

void Backend::treemapNavigateUp() {
    if (m_treemap.rootPath.isEmpty() || m_treemap.rootPath == "/")
        return;
    const QString parentPath = QFileInfo(m_treemap.rootPath).absolutePath();
    if (!parentPath.isEmpty())
        scanTreemapPath(parentPath);
}

void Backend::refreshFootprint() {
    m_footprintLoaded = true;
    const QString rootPath = m_treemap.rootPath.isEmpty() ? QDir::homePath() : m_treemap.rootPath;
    scanTreemapPath(rootPath);

    QPointer<Backend> self(this);
    const QString sysRoot = m_options.telemetryPaths.sysRoot;
    const QString procRoot = m_options.procRoot;
    QThreadPool::globalInstance()->start([self, sysRoot, procRoot] {
        const auto storage = FootprintCollector::collectStorageHealth(sysRoot);
        const auto conns = FootprintCollector::collectNetworkConnections(procRoot);
        const auto pkgs = FootprintCollector::collectPackages();
        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, storage, conns, pkgs] {
            if (!self)
                return;
            self->m_storageHealth = storage;
            self->m_connections = conns;
            self->m_packages = pkgs;
            emit self->footprintChanged();
        }, Qt::QueuedConnection);
    });
}

// Workspace 5: Probe
QVariantList Backend::probeResults() const {
    QVariantList list;
    for (const auto &r : m_probeResults)
        list.append(r.toMap());
    return list;
}

void Backend::runProbe(const QString &probeId) {
    if (m_probeRunning)
        return;
    m_cancelProbe.store(false);
    m_probeRunning = true;
    m_activeProbeId = probeId;
    emit probeChanged();

    const TelemetrySample before = activeSample();
    const double startTemp = before.cpuTempC.state == SensorState::Measured ? before.cpuTempC.value : -1.0;
    const double gpuFreq = before.gpuFreqMhz.state == SensorState::Measured ? before.gpuFreqMhz.value : -1.0;
    const double gpuTemp = before.gpuTempC.state == SensorState::Measured ? before.gpuTempC.value : -1.0;
    const QString gpuName = before.gpuName;

    QPointer<Backend> self(this);
    QThreadPool::globalInstance()->start([self, probeId, startTemp, gpuFreq, gpuTemp, gpuName] {
        ProbeResult r;
        if (probeId == "cpu")
            r = ProbeRunner::runCpuProbe(2000, self ? &self->m_cancelProbe : nullptr);
        else if (probeId == "memory")
            r = ProbeRunner::runMemoryProbe(1800, self ? &self->m_cancelProbe : nullptr);
        else if (probeId == "disk")
            r = ProbeRunner::runDiskProbe({}, self ? &self->m_cancelProbe : nullptr);
        else
            r = ProbeRunner::runGpuProbe(gpuFreq, gpuTemp, gpuName);

        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, r, startTemp]() mutable {
            if (!self)
                return;
            const TelemetrySample after = self->activeSample();
            if (r.startTempC < 0.0)
                r.startTempC = startTemp;
            const double endTemp = after.cpuTempC.state == SensorState::Measured ? after.cpuTempC.value : startTemp;
            r.peakTempC = qMax(r.peakTempC, qMax(startTemp, endTemp));
            self->m_probeResults.prepend(r);
            if (self->m_probeResults.size() > 16)
                self->m_probeResults.resize(16);
            self->m_probeRunning = false;
            self->m_activeProbeId.clear();
            emit self->probeChanged();
        }, Qt::QueuedConnection);
    });
}

void Backend::cancelProbe() {
    m_cancelProbe.store(true);
}

void Backend::refreshLocalization() {
    emit dataChanged();
    emit playbackChanged();
}

void Backend::pushSampleForTest(const TelemetrySample &sample) {
    m_liveBuffer.append(sample, 1000);
    emit dataChanged();
}

void Backend::setWorkloadsForTest(const QList<WorkloadProcess> &processes, const QList<WorkloadApp> &apps,
                                  const QList<WorkloadService> &services) {
    m_processes = processes;
    m_apps = apps;
    m_userServices = services;
    m_systemServices.clear();
    emit workloadsChanged();
}
