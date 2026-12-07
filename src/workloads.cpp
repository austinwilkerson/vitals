#include "workloads.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <pwd.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

bool readSmallFile(const QString &path, QString &out, int *errOut = nullptr, qint64 maxBytes = 256 * 1024) {
    QFile f(path);
    if (!f.exists()) {
        if (errOut) *errOut = ENOENT;
        return false;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = errno;
        return false;
    }
    out = QString::fromUtf8(f.read(maxBytes));
    if (errOut) *errOut = 0;
    return true;
}

} // namespace

QVariantMap WorkloadProcess::toMap() const {
    return {
        {"kind", "process"},
        {"pid", pid},
        {"ppid", ppid},
        {"starttime", static_cast<qulonglong>(starttime)},
        {"name", name},
        {"cmdline", cmdline},
        {"user", user},
        {"state", state},
        {"cgroup", cgroup},
        {"appGroup", appGroup},
        {"threads", threads},
        {"cpuPct", cpuPct},
        {"rssMb", rssMb},
    };
}

QVariantMap WorkloadApp::toMap() const {
    return {
        {"kind", "app"},
        {"id", id},
        {"name", name},
        {"cgroup", cgroup},
        {"processCount", processCount},
        {"threads", threads},
        {"cpuPct", cpuPct},
        {"rssMb", rssMb},
        {"pid", leadPid},
        {"starttime", static_cast<qulonglong>(leadStarttime)},
    };
}

QVariantMap WorkloadService::toMap() const {
    return {
        {"kind", "service"},
        {"unit", unit},
        {"name", unit},
        {"description", description},
        {"loadState", loadState},
        {"activeState", activeState},
        {"subState", subState},
        {"scope", scope},
        {"pid", mainPid},
    };
}

QVariantMap SocketEndpoint::toMap() const {
    return {
        {"protocol", protocol},
        {"localAddress", localAddress},
        {"localPort", localPort},
        {"remoteAddress", remoteAddress},
        {"remotePort", remotePort},
        {"state", state},
    };
}

QVariantMap ProcessDetail::toMap() const {
    QVariantList sockList;
    sockList.reserve(sockets.size());
    for (const auto &s : sockets)
        sockList.append(s.toMap());
    return {
        {"valid", valid},
        {"pid", pid},
        {"starttime", static_cast<qulonglong>(starttime)},
        {"name", name},
        {"cmdline", cmdline},
        {"user", user},
        {"state", state},
        {"cgroup", cgroup},
        {"threads", threads},
        {"rssMb", rssMb.toMap()},
        {"pssMb", pssMb.toMap()},
        {"swapMb", swapMb.toMap()},
        {"ioReadMb", ioReadMb.toMap()},
        {"ioWriteMb", ioWriteMb.toMap()},
        {"socketsState", sensorStateToString(socketsState)},
        {"socketsDetail", socketsDetail},
        {"sockets", sockList},
    };
}

WorkloadCollector::WorkloadCollector(const QString &procRoot)
    : m_procRoot(procRoot.isEmpty() ? "/proc" : procRoot) {}

QString WorkloadCollector::extractAppNameFromCgroup(const QString &cgroupPath) {
    if (cgroupPath.isEmpty())
        return {};
    const QString leaf = cgroupPath.section('/', -1);
    if (leaf.isEmpty() || leaf == "init.scope")
        return {};

    // systemd app scopes look like:
    // app-gnome-firefox-1234.scope, app-org.mozilla.firefox-abc.scope,
    // app-kitty@123.service, voxtype.service, etc.
    QString name = leaf;
    if (name.endsWith(".scope"))
        name.chop(6);
    else if (name.endsWith(".service"))
        name.chop(8);

    if (name.startsWith("app-")) {
        name = name.mid(4);
        // Strip launcher prefixes like gnome-, flatpak-, uwsm-
        static const QRegularExpression prefixRe(R"(^(?:gnome|kde|flatpak|uwsm|xdg)-)");
        name.remove(prefixRe);
        // Strip trailing instance UUID/PID suffix -12345 or -a1b2c3d4
        static const QRegularExpression suffixRe(R"(-(?:[0-9]+|[0-9a-fA-F]{6,}|[0-9a-fA-F-]+)$)");
        name.remove(suffixRe);
        // Handle reverse-DNS IDs like org.mozilla.firefox -> firefox
        if (name.count('.') >= 2 && !name.contains(' '))
            name = name.section('.', -1);
    }
    const qsizetype at = name.indexOf('@');
    if (at > 0)
        name = name.left(at);

    // Unescape systemd \x2d escapes if any
    name.replace("\\x2d", "-");
    return name;
}

QString WorkloadCollector::decodeProcNetAddress(const QString &hexAddr, bool ipv6) {
    if (!ipv6) {
        bool ok = false;
        const quint32 val = hexAddr.toUInt(&ok, 16);
        if (!ok)
            return hexAddr;
        // /proc/net/tcp stores IPv4 in host/little-endian 32-bit word on x86_64/arm64 LE
        const quint32 hostBe = qFromBigEndian<quint32>(&val);
        return QHostAddress(hostBe).toString();
    }

    if (hexAddr.size() != 32)
        return hexAddr;
    Q_IPV6ADDR addr6{};
    for (int word = 0; word < 4; ++word) {
        bool ok = false;
        const quint32 w = hexAddr.mid(word * 8, 8).toUInt(&ok, 16);
        if (!ok)
            return hexAddr;
        const quint32 be = qFromBigEndian<quint32>(&w);
        std::memcpy(&addr6.c[word * 4], &be, 4);
    }
    return QHostAddress(addr6).toString();
}

QString WorkloadCollector::decodeTcpState(const QString &hexState) {
    bool ok = false;
    const int st = hexState.toInt(&ok, 16);
    if (!ok)
        return hexState;
    switch (st) {
    case 0x01: return "ESTABLISHED";
    case 0x02: return "SYN_SENT";
    case 0x03: return "SYN_RECV";
    case 0x04: return "FIN_WAIT1";
    case 0x05: return "FIN_WAIT2";
    case 0x06: return "TIME_WAIT";
    case 0x07: return "CLOSE";
    case 0x08: return "CLOSE_WAIT";
    case 0x09: return "LAST_ACK";
    case 0x0A: return "LISTEN";
    case 0x0B: return "CLOSING";
    default: return QString("0x%1").arg(hexState);
    }
}

bool WorkloadCollector::readPidStat(qint64 pid, QString &nameOut, QString &stateOut, qint64 &ppidOut,
                                    quint64 &ticksOut, quint64 &starttimeOut, int &threadsOut,
                                    quint64 &rssPagesOut) const {
    QString line;
    if (!readSmallFile(m_procRoot + QString("/%1/stat").arg(pid), line, nullptr, 4096))
        return false;
    const qsizetype lp = line.indexOf('(');
    const qsizetype rp = line.lastIndexOf(')');
    if (lp < 0 || rp <= lp)
        return false;
    nameOut = line.mid(lp + 1, rp - lp - 1);
    const QStringList fields = line.mid(rp + 2).split(' ', Qt::SkipEmptyParts);
    if (fields.size() <= 21)
        return false;
    stateOut = fields[0];
    ppidOut = fields[1].toLongLong();
    ticksOut = fields[11].toULongLong() + fields[12].toULongLong();
    threadsOut = qMax(1, fields[17].toInt());
    starttimeOut = fields[19].toULongLong();
    rssPagesOut = fields[21].toULongLong();
    return true;
}

QString WorkloadCollector::usernameForUid(quint32 uid) const {
    if (m_uidCache.contains(uid))
        return m_uidCache.value(uid);
    struct passwd pwd{};
    struct passwd *res = nullptr;
    char buf[1024];
    QString name;
    if (getpwuid_r(uid, &pwd, buf, sizeof(buf), &res) == 0 && res)
        name = QString::fromUtf8(res->pw_name);
    else
        name = QString::number(uid);
    m_uidCache.insert(uid, name);
    return name;
}

WorkloadCollector::Snapshot WorkloadCollector::collect(int logicalCores) {
    Snapshot snap;
    const int nCores = qMax(1, logicalCores);

    // Read current total system CPU ticks from /proc/stat
    quint64 curTotalTicks = 0;
    QString statText;
    if (readSmallFile(m_procRoot + "/stat", statText, nullptr, 8192)) {
        const QString firstLine = statText.section('\n', 0, 0);
        const QStringList cols = firstLine.split(' ', Qt::SkipEmptyParts);
        for (int i = 1; i < cols.size(); ++i)
            curTotalTicks += cols[i].toULongLong();
    }
    const quint64 dTotal = (m_hasPrevCpu && curTotalTicks > m_prevTotalTicks) ? (curTotalTicks - m_prevTotalTicks) : 0;

    const QDir procDir(m_procRoot);
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    const long pageBytes = sysconf(_SC_PAGESIZE);

    QHash<qint64, QPair<quint64, quint64>> nextProcTicks;
    nextProcTicks.reserve(entries.size());

    struct AppAcc {
        WorkloadApp app;
        double maxLeadScore = -1.0;
    };
    QHash<QString, AppAcc> appMap;

    for (const QString &entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 0)
            continue;

        QString name, state;
        qint64 ppid = 0;
        quint64 ticks = 0, starttime = 0, rssPages = 0;
        int threads = 1;
        if (!readPidStat(pid, name, state, ppid, ticks, starttime, threads, rssPages))
            continue;

        nextProcTicks.insert(pid, {starttime, ticks});

        double cpuPct = 0.0;
        if (dTotal > 0 && m_prevProcTicks.contains(pid)) {
            const auto prev = m_prevProcTicks.value(pid);
            if (prev.first == starttime && ticks >= prev.second) {
                cpuPct = static_cast<double>(ticks - prev.second) * 100.0 * static_cast<double>(nCores)
                         / static_cast<double>(dTotal);
            }
        }

        const QString base = procDir.filePath(entry);
        QByteArray rawCmd;
        QFile cmdFile(base + "/cmdline");
        QString cmdline;
        if (cmdFile.open(QIODevice::ReadOnly)) {
            rawCmd = cmdFile.read(4096);
            rawCmd.replace('\0', ' ');
            cmdline = QString::fromUtf8(rawCmd).trimmed();
        }
        if (cmdline.isEmpty())
            cmdline = "[" + name + "]";

        QString cgroupText;
        QString cgroupPath;
        if (readSmallFile(base + "/cgroup", cgroupText, nullptr, 1024))
            cgroupPath = cgroupText.section('\n', 0, 0).section(':', 2).trimmed();

        const QFileInfo statInfo(base);
        const QString user = usernameForUid(statInfo.ownerId());
        const double rssMb = static_cast<double>(rssPages) * static_cast<double>(pageBytes) / (1024.0 * 1024.0);
        const QString appGroup = extractAppNameFromCgroup(cgroupPath);

        WorkloadProcess p;
        p.pid = pid;
        p.ppid = ppid;
        p.starttime = starttime;
        p.name = name;
        p.cmdline = cmdline;
        p.user = user;
        p.state = state;
        p.cgroup = cgroupPath;
        p.appGroup = appGroup;
        p.threads = threads;
        p.cpuPct = cpuPct;
        p.rssMb = rssMb;
        snap.processes.append(p);

        // Group user desktop apps / scopes / services into Apps view
        if (!appGroup.isEmpty() && (cgroupPath.contains("app.slice") || cgroupPath.contains("/app-")
                                    || cgroupPath.contains(".scope") || cgroupPath.contains("user@"))) {
            const QString groupKey = cgroupPath.section('/', -1);
            AppAcc &acc = appMap[groupKey];
            if (acc.app.id.isEmpty()) {
                acc.app.id = groupKey;
                acc.app.name = appGroup;
                acc.app.cgroup = cgroupPath;
            }
            acc.app.processCount += 1;
            acc.app.threads += threads;
            acc.app.cpuPct += cpuPct;
            acc.app.rssMb += rssMb;
            const double leadScore = cpuPct * 10.0 + rssMb;
            if (leadScore > acc.maxLeadScore) {
                acc.maxLeadScore = leadScore;
                acc.app.leadPid = pid;
                acc.app.leadStarttime = starttime;
            }
        }
    }

    m_prevProcTicks = std::move(nextProcTicks);
    m_prevTotalTicks = curTotalTicks;
    m_hasPrevCpu = true;

    snap.apps.reserve(appMap.size());
    for (auto it = appMap.constBegin(); it != appMap.constEnd(); ++it)
        snap.apps.append(it.value().app);

    return snap;
}

QHash<quint64, SocketEndpoint> WorkloadCollector::readProcNetSockets() const {
    QHash<quint64, SocketEndpoint> map;
    const struct {
        QString file;
        QString proto;
        bool ipv6;
        bool isTcp;
    } tables[] = {
        {"net/tcp", "TCP", false, true},
        {"net/tcp6", "TCP6", true, true},
        {"net/udp", "UDP", false, false},
        {"net/udp6", "UDP6", true, false},
    };

    for (const auto &t : tables) {
        QString text;
        if (!readSmallFile(m_procRoot + "/" + t.file, text, nullptr, 512 * 1024))
            continue;
        const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
        for (int i = 1; i < lines.size(); ++i) {
            const QStringList cols = lines[i].split(' ', Qt::SkipEmptyParts);
            if (cols.size() < 10)
                continue;
            bool okInode = false;
            const quint64 inode = cols[9].toULongLong(&okInode);
            if (!okInode || inode == 0)
                continue;

            const QString localHex = cols[1];
            const QString remHex = cols[2];
            SocketEndpoint ep;
            ep.protocol = t.proto;
            ep.localAddress = decodeProcNetAddress(localHex.section(':', 0, 0), t.ipv6);
            ep.localPort = localHex.section(':', 1, 1).toInt(nullptr, 16);
            ep.remoteAddress = decodeProcNetAddress(remHex.section(':', 0, 0), t.ipv6);
            ep.remotePort = remHex.section(':', 1, 1).toInt(nullptr, 16);
            ep.state = t.isTcp ? decodeTcpState(cols[3]) : "OPEN";
            map.insert(inode, ep);
        }
    }
    return map;
}

ProcessDetail WorkloadCollector::inspectProcess(qint64 pid, quint64 expectedStarttime) const {
    ProcessDetail detail;
    if (pid <= 0)
        return detail;

    QString name, state;
    qint64 ppid = 0;
    quint64 ticks = 0, starttime = 0, rssPages = 0;
    int threads = 1;
    if (!readPidStat(pid, name, state, ppid, ticks, starttime, threads, rssPages))
        return detail;

    if (expectedStarttime != 0 && starttime != expectedStarttime)
        return detail; // PID has been reused

    const QString base = m_procRoot + QString("/%1").arg(pid);
    const long pageBytes = sysconf(_SC_PAGESIZE);

    detail.valid = true;
    detail.pid = pid;
    detail.starttime = starttime;
    detail.name = name;
    detail.state = state;
    detail.threads = threads;
    detail.rssMb = {static_cast<double>(rssPages) * static_cast<double>(pageBytes) / (1024.0 * 1024.0),
                    SensorState::Measured, "MiB", "/proc/pid/stat"};

    QFile cmdFile(base + "/cmdline");
    if (cmdFile.open(QIODevice::ReadOnly)) {
        QByteArray raw = cmdFile.read(8192);
        raw.replace('\0', ' ');
        detail.cmdline = QString::fromUtf8(raw).trimmed();
    }
    if (detail.cmdline.isEmpty())
        detail.cmdline = "[" + name + "]";

    QString cg;
    if (readSmallFile(base + "/cgroup", cg, nullptr, 1024))
        detail.cgroup = cg.section('\n', 0, 0).section(':', 2).trimmed();

    detail.user = usernameForUid(QFileInfo(base).ownerId());

    // PSS & Swap from smaps_rollup
    QString smaps;
    int err = 0;
    if (readSmallFile(base + "/smaps_rollup", smaps, &err, 8192)) {
        for (const QString &line : smaps.split('\n', Qt::SkipEmptyParts)) {
            if (line.startsWith("Pss:")) {
                const double kb = line.mid(4).trimmed().section(' ', 0, 0).toDouble();
                detail.pssMb = {kb / 1024.0, SensorState::Measured, "MiB", "smaps_rollup"};
            } else if (line.startsWith("Swap:")) {
                const double kb = line.mid(5).trimmed().section(' ', 0, 0).toDouble();
                detail.swapMb = {kb / 1024.0, SensorState::Measured, "MiB", "smaps_rollup"};
            }
        }
    } else {
        const SensorState st = (err == EACCES || err == EPERM) ? SensorState::Restricted : SensorState::Unavailable;
        detail.pssMb = {0.0, st, "MiB", st == SensorState::Restricted ? "Restricted (other user)" : "Unavailable"};
        detail.swapMb = detail.pssMb;
    }

    // I/O counters from /proc/<pid>/io
    QString ioText;
    err = 0;
    if (readSmallFile(base + "/io", ioText, &err, 4096)) {
        for (const QString &line : ioText.split('\n', Qt::SkipEmptyParts)) {
            if (line.startsWith("read_bytes:")) {
                detail.ioReadMb = {line.section(':', 1).trimmed().toDouble() / (1024.0 * 1024.0),
                                   SensorState::Measured, "MiB", "/proc/pid/io"};
            } else if (line.startsWith("write_bytes:")) {
                detail.ioWriteMb = {line.section(':', 1).trimmed().toDouble() / (1024.0 * 1024.0),
                                    SensorState::Measured, "MiB", "/proc/pid/io"};
            }
        }
    } else {
        const SensorState st = (err == EACCES || err == EPERM) ? SensorState::Restricted : SensorState::Unavailable;
        detail.ioReadMb = {0.0, st, "MiB", st == SensorState::Restricted ? "Restricted (other user)" : "Unavailable"};
        detail.ioWriteMb = detail.ioReadMb;
    }

    // Open sockets / ports from /proc/<pid>/fd matched against /proc/net/{tcp,tcp6,udp,udp6}
    const QDir fdDir(base + "/fd");
    if (!fdDir.exists()) {
        detail.socketsState = SensorState::Unavailable;
        detail.socketsDetail = "fd directory missing";
        return detail;
    }

    // QDir::entryList returns empty when unreadable; test open dir permissions directly.
    if (access((base + "/fd").toUtf8().constData(), R_OK | X_OK) != 0) {
        detail.socketsState = (errno == EACCES || errno == EPERM) ? SensorState::Restricted : SensorState::Unavailable;
        detail.socketsDetail = detail.socketsState == SensorState::Restricted
                                   ? "Restricted (process owned by another user)"
                                   : "fd directory unavailable";
        return detail;
    }

    const QHash<quint64, SocketEndpoint> allSockets = readProcNetSockets();
    QSet<quint64> seenInodes;
    const QFileInfoList fds = fdDir.entryInfoList(QDir::System | QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : fds) {
        // Pseudo-symlinks like socket:[12345] are not filesystem paths, so use readlink directly.
        char linkBuf[256];
        const ssize_t n = ::readlink(fi.filePath().toUtf8().constData(), linkBuf, sizeof(linkBuf) - 1);
        if (n <= 0)
            continue;
        linkBuf[n] = '\0';
        const QString rawTarget = QString::fromUtf8(linkBuf);
        if (rawTarget.startsWith("socket:[") && rawTarget.endsWith(']')) {
            bool ok = false;
            const quint64 inode = rawTarget.mid(8, rawTarget.size() - 9).toULongLong(&ok);
            if (ok && !seenInodes.contains(inode) && allSockets.contains(inode)) {
                seenInodes.insert(inode);
                detail.sockets.append(allSockets.value(inode));
            }
        }
    }
    std::sort(detail.sockets.begin(), detail.sockets.end(), [](const SocketEndpoint &a, const SocketEndpoint &b) {
        if (a.state != b.state)
            return a.state == "LISTEN";
        return a.localPort < b.localPort;
    });
    detail.socketsState = SensorState::Measured;
    detail.socketsDetail = detail.sockets.isEmpty() ? "No active IP sockets" : QString("%1 socket(s)").arg(detail.sockets.size());
    return detail;
}

SignalResult WorkloadCollector::sendSafeSignal(qint64 pid, quint64 expectedStarttime, int sig) const {
    if (pid <= 1)
        return {false, false, true, false, "Refusing to signal kernel/init PID <= 1"};

    // Verify (pid, starttime) before opening pidfd.
    QString name, state;
    qint64 ppid = 0;
    quint64 ticks = 0, starttime = 0, rssPages = 0;
    int threads = 1;
    if (!readPidStat(pid, name, state, ppid, ticks, starttime, threads, rssPages))
        return {false, false, false, true, QString("Process %1 no longer exists").arg(pid)};

    if (expectedStarttime != 0 && starttime != expectedStarttime) {
        return {false, true, false, false,
                QString("PID %1 was reused (expected starttime %2, got %3); signal aborted")
                    .arg(pid)
                    .arg(expectedStarttime)
                    .arg(starttime)};
    }

#ifdef SYS_pidfd_open
    const int pidfd = static_cast<int>(::syscall(SYS_pidfd_open, static_cast<pid_t>(pid), 0u));
    if (pidfd >= 0) {
        // Re-verify starttime AFTER pidfd_open to close the TOCTOU window completely.
        quint64 verifyStart = 0;
        if (!readPidStat(pid, name, state, ppid, ticks, verifyStart, threads, rssPages)
            || (expectedStarttime != 0 && verifyStart != expectedStarttime)) {
            ::close(pidfd);
            return {false, true, false, false,
                    QString("PID %1 changed identity during pidfd acquisition; signal aborted").arg(pid)};
        }

#ifdef SYS_pidfd_send_signal
        const long rc = ::syscall(SYS_pidfd_send_signal, pidfd, sig, nullptr, 0u);
        const int savedErrno = errno;
        ::close(pidfd);
        if (rc == 0)
            return {true, false, false, false, QString("Delivered signal %1 via pidfd to %2 (%3)").arg(sig).arg(name).arg(pid)};
        if (savedErrno == EPERM || savedErrno == EACCES)
            return {false, false, true, false, QString("Permission denied signaling PID %1").arg(pid)};
        if (savedErrno == ESRCH)
            return {false, false, false, true, QString("Process %1 exited before signal delivery").arg(pid)};
        return {false, false, false, false, QString("pidfd_send_signal failed: %1").arg(QString::fromUtf8(std::strerror(savedErrno)))};
#else
        ::close(pidfd);
#endif
    } else if (errno != ENOSYS) {
        const int savedErrno = errno;
        if (savedErrno == ESRCH)
            return {false, false, false, true, QString("Process %1 no longer exists").arg(pid)};
        if (savedErrno == EPERM || savedErrno == EACCES)
            return {false, false, true, false, QString("Permission denied opening pidfd for PID %1").arg(pid)};
    }
#endif

    // Fallback when SYS_pidfd_open is unavailable (ENOSYS)
    if (::kill(static_cast<pid_t>(pid), sig) == 0)
        return {true, false, false, false, QString("Delivered signal %1 to %2 (%3)").arg(sig).arg(name).arg(pid)};
    const int savedErrno = errno;
    if (savedErrno == EPERM || savedErrno == EACCES)
        return {false, false, true, false, QString("Permission denied signaling PID %1").arg(pid)};
    if (savedErrno == ESRCH)
        return {false, false, false, true, QString("Process %1 no longer exists").arg(pid)};
    return {false, false, false, false, QString("kill failed: %1").arg(QString::fromUtf8(std::strerror(savedErrno)))};
}
