#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "telemetry.h"

struct BottleneckVerdict {
    QString severity = "healthy"; // healthy | warn | critical | warming
    QString category = "Healthy"; // Healthy | Memory | Disk I/O | Thermal | CPU | GPU | Gap
    QString culpritName;
    qint64 culpritPid = 0;
    double primaryValue = 0.0;
    QString summary;

    QVariantMap toMap() const;
};

struct SpikeEvent {
    qint64 startMs = 0;
    qint64 endMs = 0;
    qint64 peakMs = 0;
    int sampleIndex = -1;
    QString category;
    QString severity;
    double peakValue = 0.0;
    QString culpritName;
    QString summary;

    QVariantMap toMap() const;
};

struct CrashMarker {
    qint64 timestampMs = 0;
    qint64 pid = 0;
    QString comm;
    QString fileName;

    QVariantMap toMap() const;
};

// Rolling 1,800-tick (30 min @ 1 Hz) telemetry recorder with honest gap markers,
// automatic spike tagging, bottleneck verdict analysis, and .vitals.json I/O.
class BlackBoxBuffer {
public:
    explicit BlackBoxBuffer(int capacity = 1800);

    int capacity() const { return m_capacity; }
    void setCapacity(int capacity);
    int count() const { return m_samples.size(); }
    bool isEmpty() const { return m_samples.isEmpty(); }

    void append(TelemetrySample sample, qint64 expectedIntervalMs = 1000);
    void setSamples(const QList<TelemetrySample> &samples);
    void clear();

    const QList<TelemetrySample> &samples() const { return m_samples; }
    TelemetrySample sampleAt(int index) const;
    TelemetrySample latest() const;

    static void tagSample(TelemetrySample &sample);
    static BottleneckVerdict analyzeVerdict(const TelemetrySample &sample);
    static QString localizedVerdictText(const BottleneckVerdict &verdict, const TelemetrySample &sample);

    QList<SpikeEvent> spikesSince(qint64 windowSec, qint64 referenceNowMs = 0) const;
    static QList<CrashMarker> scanRecentCoredumps(const QString &coredumpDir = "/var/lib/systemd/coredump",
                                                  qint64 sinceMs = 0);
    static QVariantMap diffTraces(const QList<TelemetrySample> &baseline,
                                  const QList<TelemetrySample> &comparison);

    static QVariantMap hostMetadata(const TelemetrySample *sample = nullptr);
    static bool exportTrace(const QString &filePath, const QList<TelemetrySample> &samples,
                            const QVariantMap &hostMeta, QString *errorOut = nullptr);
    static bool importTrace(const QString &filePath, QList<TelemetrySample> *samplesOut,
                            QVariantMap *hostMetaOut = nullptr, QString *errorOut = nullptr);

private:
    int m_capacity = 1800;
    QList<TelemetrySample> m_samples;
};

// Lightweight headless Unix socket daemon (`vitals --daemon`) holding a 30-min
// rolling buffer under 10 MB RAM with zero GUI dependencies.
class VitalsDaemonServer : public QObject {
    Q_OBJECT

public:
    explicit VitalsDaemonServer(const QString &socketPath = {}, TelemetryPaths paths = {},
                                int sampleIntervalMs = 1000, QObject *parent = nullptr);
    ~VitalsDaemonServer() override;

    static QString defaultSocketPath();
    QString socketPath() const { return m_socketPath; }

    bool start(QString *errorOut = nullptr);
    void stop();
    int sampleCount() const { return m_buffer.count(); }
    void collectNow(); // Exposed for deterministic testing

private:
    void handleConnection();
    void processClientLine(QLocalSocket *client, const QByteArray &line);
    void broadcastTick(const TelemetrySample &sample);

    QString m_socketPath;
    int m_intervalMs = 1000;
    TelemetryCollector m_collector;
    BlackBoxBuffer m_buffer;
    QLocalServer m_server;
    QTimer m_timer;
    QElapsedTimer m_uptime;
    QList<QLocalSocket *> m_subscribers;
};
