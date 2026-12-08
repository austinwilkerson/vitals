#include "probe.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThread>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

QVariantMap ProbeResult::toMap() const {
    return {
        {"id", id},
        {"name", name},
        {"scoreValue", scoreValue},
        {"scoreUnit", scoreUnit},
        {"scoreText", scoreText},
        {"detail", detail},
        {"durationSec", durationSec},
        {"startTempC", startTempC},
        {"peakTempC", peakTempC},
        {"timestampText", timestampText},
    };
}

ProbeResult ProbeRunner::runCpuProbe(int durationMs, const std::atomic<bool> *cancel) {
    const int threads = qMax(1, QThread::idealThreadCount());
    const int durMs = qBound(200, durationMs, 10000);
    std::atomic<quint64> totalOps{0};

    QElapsedTimer timer;
    timer.start();

    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(threads));
    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&, t] {
            quint64 localOps = 0;
            quint64 acc = 0x9E3779B97F4A7C15ULL ^ static_cast<quint64>(t + 1);
            double f = 1.0001 + t * 0.001;
            while (timer.elapsed() < durMs) {
                if (cancel && cancel->load())
                    break;
                for (int i = 0; i < 4096; ++i) {
                    acc ^= acc << 13;
                    acc ^= acc >> 7;
                    acc ^= acc << 17;
                    f = f * 1.0000001 + static_cast<double>(acc & 0xFFu) * 1e-6;
                }
                localOps += 4096;
            }
            if (f == -1.0)
                totalOps.fetch_add(1); // Prevent dead-code elimination
            totalOps.fetch_add(localOps);
        });
    }
    for (auto &w : workers)
        w.join();

    const double sec = qMax(0.05, static_cast<double>(timer.elapsed()) / 1000.0);
    const double mops = static_cast<double>(totalOps.load()) / (sec * 1e6);

    ProbeResult r;
    r.id = "cpu";
    r.name = "CPU Multi-Core";
    r.scoreValue = mops;
    r.scoreUnit = "Mops/s";
    r.scoreText = QString("%1 Mops/s").arg(QString::number(mops, 'f', 1));
    r.detail = QString("%1 threads · %2 s").arg(threads).arg(QString::number(sec, 'f', 2));
    r.durationSec = sec;
    r.timestampText = QDateTime::currentDateTime().time().toString("HH:mm:ss");
    return r;
}

ProbeResult ProbeRunner::runMemoryProbe(int durationMs, const std::atomic<bool> *cancel) {
    constexpr size_t kBufBytes = 64 * 1024 * 1024; // 64 MiB streaming copy
    const int durMs = qBound(200, durationMs, 10000);
    std::vector<quint64> src(kBufBytes / sizeof(quint64), 0xA5A55A5AA5A55A5AULL);
    std::vector<quint64> dst(kBufBytes / sizeof(quint64), 0);

    QElapsedTimer timer;
    timer.start();
    quint64 bytesMoved = 0;
    while (timer.elapsed() < durMs) {
        if (cancel && cancel->load())
            break;
        std::memcpy(dst.data(), src.data(), kBufBytes);
        // Touch one element so copy cannot be elided.
        src[0] = dst[(bytesMoved / sizeof(quint64)) % dst.size()] ^ 1ULL;
        bytesMoved += kBufBytes * 2; // read + write
    }

    const double sec = qMax(0.05, static_cast<double>(timer.elapsed()) / 1000.0);
    const double gbs = static_cast<double>(bytesMoved) / (1024.0 * 1024.0 * 1024.0 * sec);

    ProbeResult r;
    r.id = "memory";
    r.name = "Memory Bandwidth";
    r.scoreValue = gbs;
    r.scoreUnit = "GiB/s";
    r.scoreText = QString("%1 GiB/s").arg(QString::number(gbs, 'f', 1));
    r.detail = QString("64 MiB stream · %1 s").arg(QString::number(sec, 'f', 2));
    r.durationSec = sec;
    r.timestampText = QDateTime::currentDateTime().time().toString("HH:mm:ss");
    return r;
}

ProbeResult ProbeRunner::runDiskProbe(const QString &tempDir, const std::atomic<bool> *cancel) {
    const QString baseDir = tempDir.isEmpty() ? QDir::tempPath() : tempDir;
    QTemporaryFile tmp(baseDir + "/vitals-probe-XXXXXX.bin");
    tmp.setAutoRemove(true);

    ProbeResult r;
    r.id = "disk";
    r.name = "Disk Sequential I/O";
    r.timestampText = QDateTime::currentDateTime().time().toString("HH:mm:ss");

    if (!tmp.open()) {
        r.scoreText = "Unavailable";
        r.detail = tmp.errorString();
        return r;
    }

    constexpr qint64 kChunk = 1024 * 1024; // 1 MiB
    constexpr int kChunks = 64;            // 64 MiB total
    QByteArray block(kChunk, 'V');

    QElapsedTimer wTimer;
    wTimer.start();
    qint64 written = 0;
    for (int i = 0; i < kChunks; ++i) {
        if (cancel && cancel->load())
            break;
        if (tmp.write(block) != kChunk)
            break;
        written += kChunk;
    }
    tmp.flush();
    const double wSec = qMax(0.01, static_cast<double>(wTimer.elapsed()) / 1000.0);
    const double writeMbps = (static_cast<double>(written) / (1024.0 * 1024.0)) / wSec;

    tmp.seek(0);
    QElapsedTimer rTimer;
    rTimer.start();
    qint64 readBytes = 0;
    while (!tmp.atEnd()) {
        if (cancel && cancel->load())
            break;
        const QByteArray got = tmp.read(kChunk);
        if (got.isEmpty())
            break;
        readBytes += got.size();
    }
    const double rSec = qMax(0.01, static_cast<double>(rTimer.elapsed()) / 1000.0);
    const double readMbps = (static_cast<double>(readBytes) / (1024.0 * 1024.0)) / rSec;

    r.scoreValue = writeMbps;
    r.scoreUnit = "MB/s";
    r.scoreText = QString("W %1 · R %2 MB/s").arg(QString::number(writeMbps, 'f', 0), QString::number(readMbps, 'f', 0));
    r.detail = QString("64 MiB temp file (auto-cleaned) · %1 s").arg(QString::number(wSec + rSec, 'f', 2));
    r.durationSec = wSec + rSec;
    return r;
}

ProbeResult ProbeRunner::runGpuProbe(double observedGpuFreqMhz, double observedGpuTempC, const QString &gpuName) {
    ProbeResult r;
    r.id = "gpu";
    r.name = "GPU Telemetry Sanity";
    r.scoreValue = observedGpuFreqMhz > 0.0 ? observedGpuFreqMhz : 0.0;
    r.scoreUnit = "MHz";
    r.scoreText = observedGpuFreqMhz > 0.0
                      ? QString("%1 MHz").arg(QString::number(observedGpuFreqMhz, 'f', 0))
                      : "Measured (no clock)";
    r.detail = QString("%1 · %2 °C")
                   .arg(gpuName.isEmpty() ? "DRM GPU" : gpuName)
                   .arg(observedGpuTempC > 0.0 ? QString::number(observedGpuTempC, 'f', 0) : "n/a");
    r.durationSec = 0.2;
    r.startTempC = observedGpuTempC;
    r.peakTempC = observedGpuTempC;
    r.timestampText = QDateTime::currentDateTime().time().toString("HH:mm:ss");
    return r;
}
