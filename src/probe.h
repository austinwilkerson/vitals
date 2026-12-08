#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>

struct ProbeResult {
    QString id; // cpu | memory | disk | gpu
    QString name;
    double scoreValue = 0.0;
    QString scoreUnit;
    QString scoreText;
    QString detail;
    double durationSec = 0.0;
    double startTempC = -1.0;
    double peakTempC = -1.0;
    QString timestampText;

    QVariantMap toMap() const;
};

// Runs short, bounded, cancellable CPU / Memory / Disk / GPU sanity probes off
// the GUI thread so the Black Box captures live thermals and power during runs.
class ProbeRunner {
public:
    static ProbeResult runCpuProbe(int durationMs = 2000, const std::atomic<bool> *cancel = nullptr);
    static ProbeResult runMemoryProbe(int durationMs = 1800, const std::atomic<bool> *cancel = nullptr);
    static ProbeResult runDiskProbe(const QString &tempDir = {}, const std::atomic<bool> *cancel = nullptr);
    static ProbeResult runGpuProbe(double observedGpuFreqMhz, double observedGpuTempC, const QString &gpuName);
};
