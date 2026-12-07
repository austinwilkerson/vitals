#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtGlobal>

// Honest sensor state matching Linux permission and hardware reality.
enum class SensorState {
    Measured,
    Unavailable,
    Restricted,
};

QString sensorStateToString(SensorState state);
SensorState sensorStateFromString(const QString &text);

struct SensorReading {
    double value = 0.0;
    SensorState state = SensorState::Unavailable;
    QString unit;
    QString detail;

    QVariantMap toMap() const;
    static SensorReading fromMap(const QVariantMap &map);
};

struct CpuCoreTelemetry {
    int id = 0;
    int physicalPackage = 0;
    int coreId = 0;
    int numaNode = 0;
    QString coreType = "Core"; // "P", "E", or "Core"
    double usagePct = 0.0;
    double freqMhz = 0.0;

    QVariantMap toMap() const;
};

struct ProcessBrief {
    qint64 pid = 0;
    quint64 starttime = 0;
    QString name;
    double cpuPct = 0.0;
    double rssMb = 0.0;
    QString state;

    QVariantMap toMap() const;
    static ProcessBrief fromMap(const QVariantMap &map);
};

struct TelemetrySample {
    qint64 timestampMs = 0;
    qint64 monotonicMs = 0;
    bool gapBefore = false;
    qint64 gapDurationMs = 0;

    // CPU
    SensorReading cpuTotal;
    double cpuUserPct = 0.0;
    double cpuSysPct = 0.0;
    double cpuIowaitPct = 0.0;
    SensorReading pCoreAvg;
    SensorReading eCoreAvg;
    int pCoreCount = 0;
    int eCoreCount = 0;
    int totalCoreCount = 0;
    int physicalCoreCount = 0;
    int numaNodeCount = 1;
    QString cpuModel;
    QList<CpuCoreTelemetry> cores;

    // GPU & VRAM
    QString gpuName;
    QString gpuDriver;
    SensorReading gpuUtil;
    SensorReading gpuVramUsedMb;
    SensorReading gpuVramTotalMb;
    SensorReading gpuGttUsedMb;
    SensorReading gpuGttTotalMb;
    SensorReading gpuTempC;
    SensorReading gpuFreqMhz;
    SensorReading gpuPowerW;

    // Memory, zRAM & Swap
    SensorReading ramUsedMb;
    SensorReading ramTotalMb;
    SensorReading ramAvailableMb;
    SensorReading zramUsedMb;
    SensorReading zramOrigMb;
    SensorReading swapUsedMb;
    SensorReading swapTotalMb;
    SensorReading ramSpec; // Value = configured MT/s if measured; detail = SMBIOS summary
    QString ramSpecText;

    // Pressure Stall Information (PSI)
    SensorReading psiCpuSome10;
    SensorReading psiMemSome10;
    SensorReading psiMemFull10;
    SensorReading psiIoSome10;
    SensorReading psiIoFull10;

    // Disk I/O
    QString primaryDisk;
    SensorReading diskReadMbps;
    SensorReading diskWriteMbps;
    SensorReading diskIops;
    SensorReading diskBusyPct;

    // Network
    QString primaryNic;
    SensorReading netRxMbps;
    SensorReading netTxMbps;
    qint64 netDrops = 0;
    qint64 netErrors = 0;

    // Power & Thermals
    SensorReading cpuPowerW;
    SensorReading batteryPowerW;
    SensorReading batteryPct;
    QString batteryStatus;
    SensorReading cpuTempC;
    SensorReading fanRpm;

    // Self-monitoring overhead
    bool selfMonitorEnabled = true;
    SensorReading selfCpuPct;
    SensorReading selfRssMb;
    double collectMs = 0.0;

    // Compact top offenders & automatic tags
    QList<ProcessBrief> topProcesses;
    QStringList spikeTags;

    QVariantMap toMap() const;
    static TelemetrySample fromMap(const QVariantMap &map);
};

// Overridable filesystem paths so unit tests run against isolated fixtures.
struct TelemetryPaths {
    QString procRoot = "/proc";
    QString sysRoot = "/sys";
    bool allowExternalProbes = true;
};

// Collects Linux-native telemetry directly from /proc and /sys without
// blocking the GUI thread or faking missing/restricted sensors.
class TelemetryCollector {
public:
    explicit TelemetryCollector(TelemetryPaths paths = {});

    void setSelfMonitorEnabled(bool enabled) { m_selfMonitorEnabled = enabled; }
    bool selfMonitorEnabled() const { return m_selfMonitorEnabled; }

    TelemetrySample sample();

    // Parses SMBIOS Type 17 records from raw /sys/firmware/dmi/tables/DMI bytes.
    static QString parseSmbiosMemorySpec(const QByteArray &dmiBytes, double *configuredMtPerSec = nullptr);
    // Parses a Linux CPU range list such as "0-7,16-19".
    static QList<int> parseCpuList(const QString &listText);

private:
    struct CpuJiffies {
        quint64 user = 0;
        quint64 nice = 0;
        quint64 system = 0;
        quint64 idle = 0;
        quint64 iowait = 0;
        quint64 irq = 0;
        quint64 softirq = 0;
        quint64 steal = 0;

        quint64 total() const { return user + nice + system + idle + iowait + irq + softirq + steal; }
        quint64 idleAll() const { return idle + iowait; }
    };

    struct DiskSnapshot {
        quint64 readSectors = 0;
        quint64 writeSectors = 0;
        quint64 reads = 0;
        quint64 writes = 0;
        quint64 ioMs = 0;
    };

    struct NetSnapshot {
        quint64 rxBytes = 0;
        quint64 txBytes = 0;
        qint64 drops = 0;
        qint64 errs = 0;
    };

    void ensureStaticTopology();
    void collectCpu(TelemetrySample &out, double dtSec);
    void collectMemory(TelemetrySample &out);
    void collectPsi(TelemetrySample &out);
    void collectDisk(TelemetrySample &out, double dtSec);
    void collectNetwork(TelemetrySample &out, double dtSec);
    void collectGpu(TelemetrySample &out);
    void collectPowerAndThermals(TelemetrySample &out, double dtSec);
    void collectSelfOverhead(TelemetrySample &out, double dtSec);
    void collectTopProcesses(TelemetrySample &out, quint64 totalCpuDelta);

    TelemetryPaths m_paths;
    bool m_selfMonitorEnabled = true;
    bool m_topologyLoaded = false;

    QString m_cpuModel;
    int m_physicalCores = 0;
    int m_numaNodes = 1;
    QHash<int, QString> m_coreTypes;
    QHash<int, int> m_corePhysicalPkg;
    QHash<int, int> m_coreIdMap;
    QHash<int, int> m_coreNumaMap;

    bool m_hasPrevSample = false;
    qint64 m_prevMonotonicMs = 0;

    CpuJiffies m_prevTotalCpu;
    QHash<int, CpuJiffies> m_prevPerCoreCpu;
    quint64 m_lastTotalCpuDelta = 0;

    QHash<QString, DiskSnapshot> m_prevDisks;
    QHash<QString, NetSnapshot> m_prevNets;

    bool m_hasPrevRapl = false;
    quint64 m_prevRaplUj = 0;
    quint64 m_raplMaxUj = 0;

    bool m_hasPrevSelf = false;
    quint64 m_prevSelfTicks = 0;
    QHash<qint64, QPair<quint64, quint64>> m_prevProcTicks; // pid -> (starttime, ticks)
};
