#include "footprint.h"

#include "workloads.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <unistd.h>

namespace {

bool readOneLine(const QString &path, QString &out) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    out = QString::fromUtf8(f.read(256)).trimmed();
    return true;
}

bool isVirtualFsPath(const QString &path) {
    return path == "/proc" || path == "/sys" || path == "/dev" || path == "/run"
           || path.startsWith("/proc/") || path.startsWith("/sys/") || path.startsWith("/dev/");
}

qint64 accumulateDirBytes(const QString &dirPath, const std::atomic<bool> *cancel,
                          int &visited, int maxEntries, bool &truncated) {
    qint64 total = 0;
    QDirIterator it(dirPath, QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (cancel && cancel->load())
            return total;
        if (++visited > maxEntries) {
            truncated = true;
            return total;
        }
        it.next();
        const QFileInfo fi = it.fileInfo();
        if (fi.isFile())
            total += fi.size();
    }
    return total;
}

} // namespace

QVariantMap TreemapNode::toMap() const {
    return {
        {"name", name},
        {"path", path},
        {"isDir", isDir},
        {"bytes", bytes},
        {"sizeMb", static_cast<double>(bytes) / (1024.0 * 1024.0)},
        {"sharePct", sharePct},
    };
}

QVariantMap TreemapResult::toMap() const {
    QVariantList list;
    list.reserve(children.size());
    for (const auto &c : children)
        list.append(c.toMap());
    return {
        {"rootPath", rootPath},
        {"totalBytes", totalBytes},
        {"totalGb", static_cast<double>(totalBytes) / (1024.0 * 1024.0 * 1024.0)},
        {"truncated", truncated},
        {"children", list},
    };
}

QVariantMap StorageHealthEntry::toMap() const {
    return {
        {"device", device},
        {"model", model},
        {"firmware", firmware},
        {"kind", kind},
        {"sizeGib", sizeGib},
        {"scheduler", scheduler},
        {"tempC", tempC},
        {"smartState", smartState},
        {"smartDetail", smartDetail},
    };
}

QVariantMap PackageFootprintEntry::toMap() const {
    return {
        {"name", name},
        {"version", version},
        {"source", source},
        {"sizeMb", sizeMb},
        {"description", description},
    };
}

QVariantMap NetworkConnectionEntry::toMap() const {
    return {
        {"protocol", protocol},
        {"localAddress", localAddress},
        {"localPort", localPort},
        {"remoteAddress", remoteAddress},
        {"remotePort", remotePort},
        {"state", state},
        {"pid", pid},
        {"processName", processName},
    };
}

TreemapResult FootprintCollector::scanDirectory(const QString &rootPath, const std::atomic<bool> *cancel,
                                                int maxEntries) {
    TreemapResult res;
    res.rootPath = rootPath;
    const QDir dir(rootPath);
    if (!dir.exists())
        return res;

    int visited = 0;
    const QFileInfoList entries = dir.entryInfoList(
        QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name);

    const int perChildBudget = qMax(5000, maxEntries / qMax(1, static_cast<int>(entries.size())));
    for (const QFileInfo &fi : entries) {
        if (cancel && cancel->load())
            break;
        const QString full = fi.absoluteFilePath();
        if (isVirtualFsPath(full))
            continue;

        qint64 bytes = 0;
        if (fi.isDir()) {
            int childVisited = 0;
            bytes = accumulateDirBytes(full, cancel, childVisited, perChildBudget, res.truncated);
            visited += childVisited;
        } else if (fi.isFile()) {
            bytes = fi.size();
            ++visited;
        }
        if (bytes > 0 || fi.isDir()) {
            res.children.append({fi.fileName(), full, fi.isDir(), bytes, 0.0});
            res.totalBytes += bytes;
        }
    }

    std::sort(res.children.begin(), res.children.end(), [](const TreemapNode &a, const TreemapNode &b) {
        return a.bytes > b.bytes;
    });
    if (res.children.size() > 36)
        res.children.resize(36);
    if (res.totalBytes > 0) {
        for (auto &n : res.children)
            n.sharePct = static_cast<double>(n.bytes) * 100.0 / static_cast<double>(res.totalBytes);
    }
    return res;
}

QList<StorageHealthEntry> FootprintCollector::collectStorageHealth(const QString &sysRoot) {
    QList<StorageHealthEntry> list;
    const QDir blockDir(sysRoot + "/block");
    for (const QString &dev : blockDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (dev.startsWith("loop") || dev.startsWith("ram") || dev.startsWith("zram") || dev.startsWith("dm-"))
            continue;
        const QString base = blockDir.filePath(dev);
        QString sizeStr;
        if (!readOneLine(base + "/size", sizeStr))
            continue;
        const quint64 sectors = sizeStr.toULongLong();
        if (sectors == 0)
            continue;

        StorageHealthEntry e;
        e.device = dev;
        e.sizeGib = (static_cast<double>(sectors) * 512.0) / (1024.0 * 1024.0 * 1024.0);

        readOneLine(base + "/device/model", e.model);
        readOneLine(base + "/device/firmware_rev", e.firmware);
        if (e.model.isEmpty())
            e.model = dev;

        QString rot;
        readOneLine(base + "/queue/rotational", rot);
        if (dev.startsWith("nvme")) e.kind = "NVMe";
        else if (dev.startsWith("mmcblk")) e.kind = "eMMC/SD";
        else e.kind = (rot == "1") ? "HDD" : "SSD";

        QString sched;
        if (readOneLine(base + "/queue/scheduler", sched)) {
            static const QRegularExpression re(R"(\[([^\]]+)\])");
            const auto m = re.match(sched);
            e.scheduler = m.hasMatch() ? m.captured(1) : sched.section(' ', 0, 0);
        }

        // Check NVMe / block hwmon temp
        const QDir hwDir(base + "/device/hwmon");
        const QStringList hws = hwDir.entryList({"hwmon*"}, QDir::Dirs);
        if (!hws.isEmpty()) {
            QString t;
            if (readOneLine(hwDir.filePath(hws.first() + "/temp1_input"), t))
                e.tempC = t.toDouble() / 1000.0;
        }

        // Check SMART state honestly (sysfs NVMe state or Restricted without CAP_SYS_RAWIO)
        QString nvmeState;
        if (readOneLine(base + "/device/state", nvmeState)) {
            e.smartState = "Measured";
            e.smartDetail = QString("NVMe link: %1").arg(nvmeState);
        } else {
            e.smartState = "Restricted";
            e.smartDetail = "Raw SMART requires elevated privileges";
        }
        list.append(e);
    }
    return list;
}

QList<NetworkConnectionEntry> FootprintCollector::collectNetworkConnections(const QString &procRoot) {
    // Build inode -> (pid, name) map for accessible user processes
    QHash<quint64, QPair<qint64, QString>> inodeOwner;
    const QDir procDir(procRoot);
    for (const QString &entry : procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 0)
            continue;
        const QString fdPath = procDir.filePath(entry + "/fd");
        if (::access(fdPath.toUtf8().constData(), R_OK | X_OK) != 0)
            continue;
        QString comm;
        readOneLine(procDir.filePath(entry + "/comm"), comm);
        const QDir fdDir(fdPath);
        for (const QFileInfo &fi : fdDir.entryInfoList(QDir::Files | QDir::System | QDir::NoDotAndDotDot)) {
            char buf[128];
            const ssize_t n = ::readlink(fi.filePath().toUtf8().constData(), buf, sizeof(buf) - 1);
            if (n <= 0)
                continue;
            buf[n] = '\0';
            const QString target = QString::fromUtf8(buf);
            if (target.startsWith("socket:[") && target.endsWith(']')) {
                const quint64 inode = target.mid(8, target.size() - 9).toULongLong();
                if (inode > 0)
                    inodeOwner.insert(inode, {pid, comm});
            }
        }
    }

    QList<NetworkConnectionEntry> out;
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
        QFile f(procRoot + "/" + t.file);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QStringList lines = QString::fromUtf8(f.read(512 * 1024)).split('\n', Qt::SkipEmptyParts);
        for (int i = 1; i < lines.size(); ++i) {
            const QStringList cols = lines[i].split(' ', Qt::SkipEmptyParts);
            if (cols.size() < 10)
                continue;
            const quint64 inode = cols[9].toULongLong();
            NetworkConnectionEntry c;
            c.protocol = t.proto;
            c.localAddress = WorkloadCollector::decodeProcNetAddress(cols[1].section(':', 0, 0), t.ipv6);
            c.localPort = cols[1].section(':', 1, 1).toInt(nullptr, 16);
            c.remoteAddress = WorkloadCollector::decodeProcNetAddress(cols[2].section(':', 0, 0), t.ipv6);
            c.remotePort = cols[2].section(':', 1, 1).toInt(nullptr, 16);
            c.state = t.isTcp ? WorkloadCollector::decodeTcpState(cols[3]) : "OPEN";
            if (inodeOwner.contains(inode)) {
                const auto owner = inodeOwner.value(inode);
                c.pid = owner.first;
                c.processName = owner.second;
            }
            out.append(c);
        }
    }

    std::sort(out.begin(), out.end(), [](const NetworkConnectionEntry &a, const NetworkConnectionEntry &b) {
        if (a.state != b.state) {
            if (a.state == "LISTEN") return true;
            if (b.state == "LISTEN") return false;
            if (a.state == "ESTABLISHED") return true;
            if (b.state == "ESTABLISHED") return false;
        }
        return a.localPort < b.localPort;
    });
    if (out.size() > 150)
        out.resize(150);
    return out;
}

QList<PackageFootprintEntry> FootprintCollector::collectPackages(const QString &pacmanLocalDir) {
    QList<PackageFootprintEntry> list;
    const QDir dbDir(pacmanLocalDir);
    if (dbDir.exists()) {
        for (const QString &pkgDir : dbDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            QFile f(dbDir.filePath(pkgDir + "/desc"));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QStringList lines = QString::fromUtf8(f.read(16384)).split('\n');
            PackageFootprintEntry e;
            e.source = "pacman";
            QString section;
            for (const QString &line : lines) {
                if (line.startsWith('%') && line.endsWith('%')) {
                    section = line;
                    continue;
                }
                if (line.isEmpty())
                    continue;
                if (section == "%NAME%" && e.name.isEmpty()) e.name = line;
                else if (section == "%VERSION%" && e.version.isEmpty()) e.version = line;
                else if (section == "%DESC%" && e.description.isEmpty()) e.description = line;
                else if (section == "%SIZE%") e.sizeMb = line.toDouble() / (1024.0 * 1024.0);
            }
            if (!e.name.isEmpty())
                list.append(e);
        }
    }

    // Optional Flatpak apps if installed
    const QString flatpak = QStandardPaths::findExecutable("flatpak");
    if (!flatpak.isEmpty() && pacmanLocalDir == "/var/lib/pacman/local") {
        QProcess proc;
        proc.start(flatpak, {"list", "--app", "--columns=name,version,size,description"});
        if (proc.waitForFinished(1500) && proc.exitCode() == 0) {
            for (const QString &line : QString::fromUtf8(proc.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
                const QStringList cols = line.split('\t');
                if (cols.size() < 3)
                    continue;
                PackageFootprintEntry e;
                e.name = cols[0].trimmed();
                e.version = cols[1].trimmed();
                e.source = "flatpak";
                const QString sz = cols[2].trimmed();
                const double val = sz.section(' ', 0, 0).toDouble();
                if (sz.contains("GB", Qt::CaseInsensitive)) e.sizeMb = val * 1024.0;
                else if (sz.contains("kB", Qt::CaseInsensitive)) e.sizeMb = val / 1024.0;
                else e.sizeMb = val;
                if (cols.size() >= 4)
                    e.description = cols[3].trimmed();
                list.append(e);
            }
        }
    }

    std::sort(list.begin(), list.end(), [](const PackageFootprintEntry &a, const PackageFootprintEntry &b) {
        return a.sizeMb > b.sizeMb;
    });
    if (list.size() > 150)
        list.resize(150);
    return list;
}
