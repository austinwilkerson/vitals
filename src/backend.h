#pragma once

#include <QLocalSocket>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "blackbox.h"
#include "filepicker.h"
#include "settings.h"
#include "telemetry.h"
#include "theme.h"
#include "workloads.h"

class QWindow;

// Runs Linux /proc & /sys collectors off the GUI thread.
class TelemetryWorker : public QObject {
    Q_OBJECT

public:
    explicit TelemetryWorker(TelemetryPaths paths, QString procRoot, QObject *parent = nullptr);

public slots:
    void collectTelemetry(bool selfMonitorEnabled);
    void collectWorkloads(int logicalCores);

signals:
    void telemetryReady(const TelemetrySample &sample);
    void workloadsReady(const QList<WorkloadProcess> &processes, const QList<WorkloadApp> &apps);

private:
    TelemetryCollector m_telemetry;
    WorkloadCollector m_workloads;
};

struct BackendOptions {
    QString socketPath;
    TelemetryPaths telemetryPaths;
    QString procRoot = "/proc";
    bool enableBackgroundTimers = true;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(int workspace READ workspace WRITE setWorkspace NOTIFY workspaceChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY playbackChanged)
    Q_PROPERTY(bool daemonConnected READ daemonConnected NOTIFY playbackChanged)
    Q_PROPERTY(bool replayMode READ replayMode NOTIFY playbackChanged)
    Q_PROPERTY(QString replayFileName READ replayFileName NOTIFY playbackChanged)
    Q_PROPERTY(int scrubIndex READ scrubIndex NOTIFY playbackChanged)
    Q_PROPERTY(int sampleCount READ sampleCount NOTIFY dataChanged)
    Q_PROPERTY(QString historyWindowText READ historyWindowText NOTIFY dataChanged)
    Q_PROPERTY(QString selectedTimestampText READ selectedTimestampText NOTIFY dataChanged)
    Q_PROPERTY(QString selectedRelativeText READ selectedRelativeText NOTIFY dataChanged)

    Q_PROPERTY(QVariantMap verdict READ verdict NOTIFY dataChanged)
    Q_PROPERTY(QVariantMap currentSample READ currentSample NOTIFY dataChanged)
    Q_PROPERTY(QVariantList timelineSeries READ timelineSeries NOTIFY dataChanged)
    Q_PROPERTY(QVariantList spikes READ spikes NOTIFY dataChanged)

    Q_PROPERTY(QString workloadFilter READ workloadFilter WRITE setWorkloadFilter NOTIFY workloadsChanged)
    Q_PROPERTY(QString workloadSearch READ workloadSearch WRITE setWorkloadSearch NOTIFY workloadsChanged)
    Q_PROPERTY(QString workloadSort READ workloadSort WRITE setWorkloadSort NOTIFY workloadsChanged)
    Q_PROPERTY(QVariantList workloadRows READ workloadRows NOTIFY workloadsChanged)
    Q_PROPERTY(bool drawerOpen READ drawerOpen NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedKind READ selectedKind NOTIFY selectionChanged)
    Q_PROPERTY(qint64 selectedPid READ selectedPid NOTIFY selectionChanged)
    Q_PROPERTY(quint64 selectedStarttime READ selectedStarttime NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedUnit READ selectedUnit NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedServiceScope READ selectedServiceScope NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedDetail READ selectedDetail NOTIFY selectionChanged)

    Q_PROPERTY(QString statusBanner READ statusBanner NOTIFY statusChanged)
    Q_PROPERTY(bool statusIsError READ statusIsError NOTIFY statusChanged)

public:
    explicit Backend(Theme *theme = nullptr, Settings *settings = nullptr, FilePicker *filePicker = nullptr,
                     BackendOptions options = {}, QObject *parent = nullptr);
    ~Backend() override;

    int workspace() const { return m_workspace; }
    Q_INVOKABLE void setWorkspace(int ws);

    bool paused() const { return m_paused; }
    bool daemonConnected() const { return m_daemonConnected; }
    bool replayMode() const { return m_replayMode; }
    QString replayFileName() const { return m_replayFileName; }
    int scrubIndex() const { return m_scrubIndex; }
    int sampleCount() const;
    QString historyWindowText() const;
    QString selectedTimestampText() const;
    QString selectedRelativeText() const;

    QVariantMap verdict() const;
    QVariantMap currentSample() const;
    QVariantList timelineSeries() const;
    QVariantList spikes() const;

    QString workloadFilter() const { return m_workloadFilter; }
    Q_INVOKABLE void setWorkloadFilter(const QString &filter);
    QString workloadSearch() const { return m_workloadSearch; }
    Q_INVOKABLE void setWorkloadSearch(const QString &search);
    QString workloadSort() const { return m_workloadSort; }
    Q_INVOKABLE void setWorkloadSort(const QString &sort);
    QVariantList workloadRows() const;

    bool drawerOpen() const { return m_drawerOpen; }
    QString selectedKind() const { return m_selectedKind; }
    qint64 selectedPid() const { return m_selectedPid; }
    quint64 selectedStarttime() const { return m_selectedStarttime; }
    QString selectedUnit() const { return m_selectedUnit; }
    QString selectedServiceScope() const { return m_selectedServiceScope; }
    QVariantMap selectedDetail() const { return m_selectedDetail; }

    QString statusBanner() const { return m_statusBanner; }
    bool statusIsError() const { return m_statusIsError; }

    Q_INVOKABLE void togglePaused();
    Q_INVOKABLE void scrubTo(int index);
    Q_INVOKABLE void scrubStep(int delta);
    Q_INVOKABLE void jumpToLive();
    Q_INVOKABLE void exitReplayMode();
    Q_INVOKABLE void clearStatus();

    Q_INVOKABLE void exportTrace(QWindow *window = nullptr);
    Q_INVOKABLE void importTrace(QWindow *window = nullptr);
    Q_INVOKABLE bool loadTraceFile(const QString &path);
    Q_INVOKABLE bool saveTraceFile(const QString &path);

    Q_INVOKABLE void selectWorkload(const QString &kind, qint64 pid, quint64 starttime,
                                    const QString &unit = {}, const QString &scope = {});
    Q_INVOKABLE void closeDrawer();
    Q_INVOKABLE void signalSelectedProcess(const QString &signalName);
    Q_INVOKABLE void controlSelectedService(const QString &action);
    Q_INVOKABLE void refreshWorkloadsNow();
    Q_INVOKABLE void refreshLocalization();

    // Deterministic hooks for unit & offscreen UI tests
    void pushSampleForTest(const TelemetrySample &sample);
    void setWorkloadsForTest(const QList<WorkloadProcess> &processes, const QList<WorkloadApp> &apps,
                             const QList<WorkloadService> &services);

signals:
    void workspaceChanged();
    void playbackChanged();
    void dataChanged();
    void workloadsChanged();
    void selectionChanged();
    void statusChanged();

    void requestCollectTelemetry(bool selfMonitorEnabled);
    void requestCollectWorkloads(int logicalCores);

private:
    const BlackBoxBuffer &activeBuffer() const;
    TelemetrySample activeSample() const;
    void connectToDaemon();
    void handleDaemonMessage(const QByteArray &line);
    void refreshServicesAsync();
    void refreshSelectedDetail();
    void setStatus(const QString &msg, bool isError = false);

    Theme *m_theme = nullptr;
    Settings *m_settings = nullptr;
    FilePicker *m_filePicker = nullptr;
    BackendOptions m_options;

    int m_workspace = 0;
    bool m_paused = false;
    bool m_daemonConnected = false;
    bool m_replayMode = false;
    QString m_replayFileName;
    int m_scrubIndex = -1;

    BlackBoxBuffer m_liveBuffer;
    BlackBoxBuffer m_replayBuffer;
    QVariantMap m_replayHostMeta;

    QThread m_workerThread;
    TelemetryWorker *m_worker = nullptr;
    QTimer m_sampleTimer;
    QTimer m_workloadTimer;
    QTimer m_daemonRetryTimer;
    QLocalSocket m_daemonSocket;

    WorkloadCollector m_workloadHelper;
    QString m_workloadFilter = "apps";
    QString m_workloadSearch;
    QString m_workloadSort = "cpu";
    QList<WorkloadProcess> m_processes;
    QList<WorkloadApp> m_apps;
    QList<WorkloadService> m_userServices;
    QList<WorkloadService> m_systemServices;

    bool m_drawerOpen = false;
    QString m_selectedKind;
    qint64 m_selectedPid = 0;
    quint64 m_selectedStarttime = 0;
    QString m_selectedUnit;
    QString m_selectedServiceScope;
    QVariantMap m_selectedDetail;

    QString m_statusBanner;
    bool m_statusIsError = false;
};
