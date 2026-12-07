#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include "telemetry.h"

struct WorkloadProcess {
    qint64 pid = 0;
    qint64 ppid = 0;
    quint64 starttime = 0;
    QString name;
    QString cmdline;
    QString user;
    QString state;
    QString cgroup;
    QString appGroup;
    int threads = 1;
    double cpuPct = 0.0;
    double rssMb = 0.0;

    QVariantMap toMap() const;
};

struct WorkloadApp {
    QString id;
    QString name;
    QString cgroup;
    int processCount = 0;
    int threads = 0;
    double cpuPct = 0.0;
    double rssMb = 0.0;
    qint64 leadPid = 0;
    quint64 leadStarttime = 0;

    QVariantMap toMap() const;
};

struct WorkloadService {
    QString unit;
    QString description;
    QString loadState;
    QString activeState;
    QString subState;
    QString scope; // "user" or "system"
    qint64 mainPid = 0;

    QVariantMap toMap() const;
};

struct SocketEndpoint {
    QString protocol; // TCP, TCP6, UDP, UDP6
    QString localAddress;
    int localPort = 0;
    QString remoteAddress;
    int remotePort = 0;
    QString state;

    QVariantMap toMap() const;
};

struct ProcessDetail {
    bool valid = false;
    qint64 pid = 0;
    quint64 starttime = 0;
    QString name;
    QString cmdline;
    QString user;
    QString state;
    QString cgroup;
    int threads = 0;
    SensorReading rssMb;
    SensorReading pssMb;
    SensorReading swapMb;
    SensorReading ioReadMb;
    SensorReading ioWriteMb;
    SensorState socketsState = SensorState::Unavailable;
    QString socketsDetail;
    QList<SocketEndpoint> sockets;

    QVariantMap toMap() const;
};

struct SignalResult {
    bool ok = false;
    bool pidReused = false;
    bool permissionDenied = false;
    bool notFound = false;
    QString message;
};

// Collects /proc processes, cgroup app groups, socket/port mappings, and
// executes PID-reuse-safe signals via pidfd_open + (pid, starttime) checks.
class WorkloadCollector {
public:
    explicit WorkloadCollector(const QString &procRoot = "/proc");

    struct Snapshot {
        QList<WorkloadProcess> processes;
        QList<WorkloadApp> apps;
    };

    Snapshot collect(int logicalCores = 1);
    ProcessDetail inspectProcess(qint64 pid, quint64 expectedStarttime) const;
    SignalResult sendSafeSignal(qint64 pid, quint64 expectedStarttime, int sig) const;

    static QString extractAppNameFromCgroup(const QString &cgroupPath);
    static QString decodeProcNetAddress(const QString &hexAddr, bool ipv6);
    static QString decodeTcpState(const QString &hexState);

private:
    bool readPidStat(qint64 pid, QString &nameOut, QString &stateOut, qint64 &ppidOut,
                     quint64 &ticksOut, quint64 &starttimeOut, int &threadsOut, quint64 &rssPagesOut) const;
    QString usernameForUid(quint32 uid) const;
    QHash<quint64, SocketEndpoint> readProcNetSockets() const;

    QString m_procRoot;
    bool m_hasPrevCpu = false;
    quint64 m_prevTotalTicks = 0;
    QHash<qint64, QPair<quint64, quint64>> m_prevProcTicks;
    mutable QHash<quint32, QString> m_uidCache;
};
