#include "telemetry.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <unistd.h>

namespace {

enum class ReadStatus { Ok, Missing, Restricted, Error };

ReadStatus readText(const QString &path, QString &out, qint64 maxBytes = 1024 * 1024) {
    QFile file(path);
    if (!file.exists())
        return ReadStatus::Missing;
    if (!file.open(QIODevice::ReadOnly)) {
        if (errno == EACCES || errno == EPERM)
            return ReadStatus::Restricted;
        return ReadStatus::Error;
    }
    out = QString::fromUtf8(file.read(maxBytes));
    return ReadStatus::Ok;
}

ReadStatus readBytes(const QString &path, QByteArray &out, qint64 maxBytes = 256 * 1024) {
    QFile file(path);
    if (!file.exists())
        return ReadStatus::Missing;
    if (!file.open(QIODevice::ReadOnly)) {
        if (errno == EACCES || errno == EPERM)
            return ReadStatus::Restricted;
        return ReadStatus::Error;
    }
    out = file.read(maxBytes);
    return ReadStatus::Ok;
}

ReadStatus readDouble(const QString &path, double &out) {
    QString text;
    const ReadStatus st = readText(path, text, 128);
    if (st != ReadStatus::Ok)
        return st;
    bool ok = false;
    const double val = text.trimmed().toDouble(&ok);
    if (!ok)
        return ReadStatus::Error;
    out = val;
    return ReadStatus::Ok;
}

ReadStatus readUInt64(const QString &path, quint64 &out) {
    QString text;
    const ReadStatus st = readText(path, text, 128);
    if (st != ReadStatus::Ok)
        return st;
    bool ok = false;
    const quint64 val = text.trimmed().toULongLong(&ok);
    if (!ok)
        return ReadStatus::Error;
    out = val;
    return ReadStatus::Ok;
}

SensorReading makeFromStatus(ReadStatus st, const QString &unit, const QString &missingDetail,
                             const QString &restrictedDetail) {
    SensorReading r;
    r.unit = unit;
    if (st == ReadStatus::Restricted) {
        r.state = SensorState::Restricted;
        r.detail = restrictedDetail;
    } else {
        r.state = SensorState::Unavailable;
        r.detail = missingDetail;
    }
    return r;
}

bool isVirtualBlockDevice(const QString &name) {
    return name.startsWith("loop") || name.startsWith("ram") || name.startsWith("zram")
           || name.startsWith("dm-") || name.startsWith("sr");
}

bool isPartitionName(const QString &sysRoot, const QString &name) {
    if (QFileInfo::exists(sysRoot + "/class/block/" + name + "/partition"))
        return true;
    static const QRegularExpression nvmePart(R"(^(nvme\d+n\d+|mmcblk\d+)p\d+$)");
    static const QRegularExpression sdPart(R"(^(sd|vd|hd|xvd)[a-z]+\d+$)");
    return nvmePart.match(name).hasMatch() || sdPart.match(name).hasMatch();
}

bool parsePsiLine(const QString &line, double &avg10) {
    static const QRegularExpression re(R"(avg10=([0-9]+(?:\.[0-9]+)?))");
    const auto m = re.match(line);
    if (!m.hasMatch())
        return false;
    avg10 = m.captured(1).toDouble();
    return true;
}

QString smbiosMemoryTypeName(quint8 type) {
    switch (type) {
    case 0x18: return "DDR3";
    case 0x1A: return "DDR4";
    case 0x1B: return "LPDDR";
    case 0x1C: return "LPDDR2";
    case 0x1D: return "LPDDR3";
    case 0x1E: return "LPDDR4";
    case 0x22: return "DDR5";
    case 0x23: return "LPDDR5";
    default: return {};
    }
}

double parseFdInfoSizeMb(const QString &valStr) {
    const QStringList parts = valStr.trimmed().split(' ', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return 0.0;
    bool ok = false;
    const double num = parts[0].toDouble(&ok);
    if (!ok)
        return 0.0;
    if (parts.size() < 2)
        return num / (1024.0 * 1024.0);
    const QString unit = parts[1].toLower();
    if (unit == "kib" || unit == "kb") return num / 1024.0;
    if (unit == "mib" || unit == "mb") return num;
    if (unit == "gib" || unit == "gb") return num * 1024.0;
    return num / (1024.0 * 1024.0);
}

QString parseActiveScheduler(const QString &schedText) {
    static const QRegularExpression activeRe(R"(\[([^\]]+)\])");
    const auto m = activeRe.match(schedText);
    return m.hasMatch() ? m.captured(1) : schedText.trimmed().section(' ', 0, 0);
}

} // namespace

QString sensorStateToString(SensorState state) {
    switch (state) {
    case SensorState::Measured: return "Measured";
    case SensorState::Restricted: return "Restricted";
    case SensorState::Unavailable: return "Unavailable";
    }
    return "Unavailable";
}

SensorState sensorStateFromString(const QString &text) {
    if (text == "Measured" || text == "measured")
        return SensorState::Measured;
    if (text == "Restricted" || text == "restricted")
        return SensorState::Restricted;
    return SensorState::Unavailable;
}

QVariantMap SensorReading::toMap() const {
    return {
        {"value", value},
        {"state", sensorStateToString(state)},
        {"unit", unit},
        {"detail", detail},
    };
}

SensorReading SensorReading::fromMap(const QVariantMap &map) {
    SensorReading r;
    r.value = map.value("value").toDouble();
    r.state = sensorStateFromString(map.value("state").toString());
    r.unit = map.value("unit").toString();
    r.detail = map.value("detail").toString();
    return r;
}

QVariantMap CpuCoreTelemetry::toMap() const {
    return {
        {"id", id},
        {"physicalPackage", physicalPackage},
        {"coreId", coreId},
        {"numaNode", numaNode},
        {"coreType", coreType},
        {"usagePct", usagePct},
        {"freqMhz", freqMhz},
    };
}

QVariantMap ProcessBrief::toMap() const {
    return {
        {"pid", pid},
        {"starttime", static_cast<qulonglong>(starttime)},
        {"name", name},
        {"cpuPct", cpuPct},
        {"rssMb", rssMb},
        {"state", state},
    };
}

ProcessBrief ProcessBrief::fromMap(const QVariantMap &map) {
    ProcessBrief p;
    p.pid = map.value("pid").toLongLong();
    p.starttime = map.value("starttime").toULongLong();
    p.name = map.value("name").toString();
    p.cpuPct = map.value("cpuPct").toDouble();
    p.rssMb = map.value("rssMb").toDouble();
    p.state = map.value("state").toString();
    return p;
}

QVariantMap GpuClientBrief::toMap() const {
    return {
        {"pid", pid},
        {"name", name},
        {"driver", driver},
        {"vramMb", vramMb},
        {"gttMb", gttMb},
        {"enginePct", enginePct},
    };
}

GpuClientBrief GpuClientBrief::fromMap(const QVariantMap &map) {
    GpuClientBrief c;
    c.pid = map.value("pid").toLongLong();
    c.name = map.value("name").toString();
    c.driver = map.value("driver").toString();
    c.vramMb = map.value("vramMb").toDouble();
    c.gttMb = map.value("gttMb").toDouble();
    c.enginePct = map.value("enginePct").toDouble();
    return c;
}

QVariantMap DiskDeviceTelemetry::toMap() const {
    return {
        {"name", name},
        {"readMbps", readMbps},
        {"writeMbps", writeMbps},
        {"iops", iops},
        {"busyPct", busyPct},
        {"scheduler", scheduler},
    };
}

DiskDeviceTelemetry DiskDeviceTelemetry::fromMap(const QVariantMap &map) {
    DiskDeviceTelemetry d;
    d.name = map.value("name").toString();
    d.readMbps = map.value("readMbps").toDouble();
    d.writeMbps = map.value("writeMbps").toDouble();
    d.iops = map.value("iops").toDouble();
    d.busyPct = map.value("busyPct").toDouble();
    d.scheduler = map.value("scheduler").toString();
    return d;
}

QVariantMap NetInterfaceTelemetry::toMap() const {
    return {
        {"name", name},
        {"rxMbps", rxMbps},
        {"txMbps", txMbps},
        {"drops", drops},
        {"errors", errors},
        {"linkSpeedMbps", linkSpeedMbps},
        {"operstate", operstate},
    };
}

NetInterfaceTelemetry NetInterfaceTelemetry::fromMap(const QVariantMap &map) {
    NetInterfaceTelemetry n;
    n.name = map.value("name").toString();
    n.rxMbps = map.value("rxMbps").toDouble();
    n.txMbps = map.value("txMbps").toDouble();
    n.drops = map.value("drops").toLongLong();
    n.errors = map.value("errors").toLongLong();
    n.linkSpeedMbps = map.value("linkSpeedMbps", -1).toInt();
    n.operstate = map.value("operstate").toString();
    return n;
}

QVariantMap ThermalSensorTelemetry::toMap() const {
    return {{"source", source}, {"label", label}, {"tempC", tempC}};
}

ThermalSensorTelemetry ThermalSensorTelemetry::fromMap(const QVariantMap &map) {
    return {map.value("source").toString(), map.value("label").toString(), map.value("tempC").toDouble()};
}

QVariantMap FanSensorTelemetry::toMap() const {
    return {{"source", source}, {"label", label}, {"rpm", rpm}};
}

FanSensorTelemetry FanSensorTelemetry::fromMap(const QVariantMap &map) {
    return {map.value("source").toString(), map.value("label").toString(), map.value("rpm").toDouble()};
}

QVariantMap TelemetrySample::toMap() const {
    QVariantList coreList, procList, gpuClientList, diskList, netList, thermalList, fanList;
    coreList.reserve(cores.size());
    for (const auto &c : cores) coreList.append(c.toMap());
    procList.reserve(topProcesses.size());
    for (const auto &p : topProcesses) procList.append(p.toMap());
    gpuClientList.reserve(gpuClients.size());
    for (const auto &g : gpuClients) gpuClientList.append(g.toMap());
    diskList.reserve(disks.size());
    for (const auto &d : disks) diskList.append(d.toMap());
    netList.reserve(netInterfaces.size());
    for (const auto &n : netInterfaces) netList.append(n.toMap());
    thermalList.reserve(thermals.size());
    for (const auto &t : thermals) thermalList.append(t.toMap());
    fanList.reserve(fans.size());
    for (const auto &f : fans) fanList.append(f.toMap());

    return {
        {"timestampMs", timestampMs},
        {"monotonicMs", monotonicMs},
        {"gapBefore", gapBefore},
        {"gapDurationMs", gapDurationMs},
        {"cpuTotal", cpuTotal.toMap()},
        {"cpuUserPct", cpuUserPct},
        {"cpuSysPct", cpuSysPct},
        {"cpuIowaitPct", cpuIowaitPct},
        {"pCoreAvg", pCoreAvg.toMap()},
        {"eCoreAvg", eCoreAvg.toMap()},
        {"pCoreCount", pCoreCount},
        {"eCoreCount", eCoreCount},
        {"totalCoreCount", totalCoreCount},
        {"physicalCoreCount", physicalCoreCount},
        {"numaNodeCount", numaNodeCount},
        {"cpuModel", cpuModel},
        {"cpuGovernor", cpuGovernor},
        {"load1", load1},
        {"load5", load5},
        {"load15", load15},
        {"ctxSwitchesPerSec", ctxSwitchesPerSec},
        {"interruptsPerSec", interruptsPerSec},
        {"cores", coreList},
        {"gpuName", gpuName},
        {"gpuDriver", gpuDriver},
        {"gpuPcieLink", gpuPcieLink},
        {"gpuUtil", gpuUtil.toMap()},
        {"gpuVramUsedMb", gpuVramUsedMb.toMap()},
        {"gpuVramTotalMb", gpuVramTotalMb.toMap()},
        {"gpuGttUsedMb", gpuGttUsedMb.toMap()},
        {"gpuGttTotalMb", gpuGttTotalMb.toMap()},
        {"gpuTempC", gpuTempC.toMap()},
        {"gpuFreqMhz", gpuFreqMhz.toMap()},
        {"gpuPowerW", gpuPowerW.toMap()},
        {"gpuPowerCapW", gpuPowerCapW.toMap()},
        {"gpuClients", gpuClientList},
        {"ramUsedMb", ramUsedMb.toMap()},
        {"ramTotalMb", ramTotalMb.toMap()},
        {"ramAvailableMb", ramAvailableMb.toMap()},
        {"memActiveAnonMb", memActiveAnonMb},
        {"memFileCacheMb", memFileCacheMb},
        {"memSlabMb", memSlabMb},
        {"memBuffersMb", memBuffersMb},
        {"memDirtyMb", memDirtyMb},
        {"memWritebackMb", memWritebackMb},
        {"zramUsedMb", zramUsedMb.toMap()},
        {"zramOrigMb", zramOrigMb.toMap()},
        {"swapUsedMb", swapUsedMb.toMap()},
        {"swapTotalMb", swapTotalMb.toMap()},
        {"ramSpec", ramSpec.toMap()},
        {"ramSpecText", ramSpecText},
        {"psiCpuSome10", psiCpuSome10.toMap()},
        {"psiMemSome10", psiMemSome10.toMap()},
        {"psiMemFull10", psiMemFull10.toMap()},
        {"psiIoSome10", psiIoSome10.toMap()},
        {"psiIoFull10", psiIoFull10.toMap()},
        {"primaryDisk", primaryDisk},
        {"diskReadMbps", diskReadMbps.toMap()},
        {"diskWriteMbps", diskWriteMbps.toMap()},
        {"diskIops", diskIops.toMap()},
        {"diskBusyPct", diskBusyPct.toMap()},
        {"disks", diskList},
        {"primaryNic", primaryNic},
        {"netRxMbps", netRxMbps.toMap()},
        {"netTxMbps", netTxMbps.toMap()},
        {"netDrops", netDrops},
        {"netErrors", netErrors},
        {"netInterfaces", netList},
        {"cpuPowerW", cpuPowerW.toMap()},
        {"batteryPowerW", batteryPowerW.toMap()},
        {"batteryPct", batteryPct.toMap()},
        {"batteryHealthPct", batteryHealthPct.toMap()},
        {"batteryCycles", batteryCycles},
        {"batteryStatus", batteryStatus},
        {"cpuTempC", cpuTempC.toMap()},
        {"fanRpm", fanRpm.toMap()},
        {"thermals", thermalList},
        {"fans", fanList},
        {"selfMonitorEnabled", selfMonitorEnabled},
        {"selfCpuPct", selfCpuPct.toMap()},
        {"selfRssMb", selfRssMb.toMap()},
        {"collectMs", collectMs},
        {"topProcesses", procList},
        {"spikeTags", spikeTags},
    };
}

TelemetrySample TelemetrySample::fromMap(const QVariantMap &map) {
    TelemetrySample s;
    s.timestampMs = map.value("timestampMs").toLongLong();
    s.monotonicMs = map.value("monotonicMs").toLongLong();
    s.gapBefore = map.value("gapBefore").toBool();
    s.gapDurationMs = map.value("gapDurationMs").toLongLong();

    s.cpuTotal = SensorReading::fromMap(map.value("cpuTotal").toMap());
    s.cpuUserPct = map.value("cpuUserPct").toDouble();
    s.cpuSysPct = map.value("cpuSysPct").toDouble();
    s.cpuIowaitPct = map.value("cpuIowaitPct").toDouble();
    s.pCoreAvg = SensorReading::fromMap(map.value("pCoreAvg").toMap());
    s.eCoreAvg = SensorReading::fromMap(map.value("eCoreAvg").toMap());
    s.pCoreCount = map.value("pCoreCount").toInt();
    s.eCoreCount = map.value("eCoreCount").toInt();
    s.totalCoreCount = map.value("totalCoreCount").toInt();
    s.physicalCoreCount = map.value("physicalCoreCount").toInt();
    s.numaNodeCount = map.value("numaNodeCount", 1).toInt();
    s.cpuModel = map.value("cpuModel").toString();
    s.cpuGovernor = map.value("cpuGovernor").toString();
    s.load1 = map.value("load1").toDouble();
    s.load5 = map.value("load5").toDouble();
    s.load15 = map.value("load15").toDouble();
    s.ctxSwitchesPerSec = map.value("ctxSwitchesPerSec").toDouble();
    s.interruptsPerSec = map.value("interruptsPerSec").toDouble();

    for (const QVariant &v : map.value("cores").toList()) {
        const QVariantMap cm = v.toMap();
        CpuCoreTelemetry c;
        c.id = cm.value("id").toInt();
        c.physicalPackage = cm.value("physicalPackage").toInt();
        c.coreId = cm.value("coreId").toInt();
        c.numaNode = cm.value("numaNode").toInt();
        c.coreType = cm.value("coreType", "Core").toString();
        c.usagePct = cm.value("usagePct").toDouble();
        c.freqMhz = cm.value("freqMhz").toDouble();
        s.cores.append(c);
    }

    s.gpuName = map.value("gpuName").toString();
    s.gpuDriver = map.value("gpuDriver").toString();
    s.gpuPcieLink = map.value("gpuPcieLink").toString();
    s.gpuUtil = SensorReading::fromMap(map.value("gpuUtil").toMap());
    s.gpuVramUsedMb = SensorReading::fromMap(map.value("gpuVramUsedMb").toMap());
    s.gpuVramTotalMb = SensorReading::fromMap(map.value("gpuVramTotalMb").toMap());
    s.gpuGttUsedMb = SensorReading::fromMap(map.value("gpuGttUsedMb").toMap());
    s.gpuGttTotalMb = SensorReading::fromMap(map.value("gpuGttTotalMb").toMap());
    s.gpuTempC = SensorReading::fromMap(map.value("gpuTempC").toMap());
    s.gpuFreqMhz = SensorReading::fromMap(map.value("gpuFreqMhz").toMap());
    s.gpuPowerW = SensorReading::fromMap(map.value("gpuPowerW").toMap());
    s.gpuPowerCapW = SensorReading::fromMap(map.value("gpuPowerCapW").toMap());
    for (const QVariant &v : map.value("gpuClients").toList())
        s.gpuClients.append(GpuClientBrief::fromMap(v.toMap()));

    s.ramUsedMb = SensorReading::fromMap(map.value("ramUsedMb").toMap());
    s.ramTotalMb = SensorReading::fromMap(map.value("ramTotalMb").toMap());
    s.ramAvailableMb = SensorReading::fromMap(map.value("ramAvailableMb").toMap());
    s.memActiveAnonMb = map.value("memActiveAnonMb").toDouble();
    s.memFileCacheMb = map.value("memFileCacheMb").toDouble();
    s.memSlabMb = map.value("memSlabMb").toDouble();
    s.memBuffersMb = map.value("memBuffersMb").toDouble();
    s.memDirtyMb = map.value("memDirtyMb").toDouble();
    s.memWritebackMb = map.value("memWritebackMb").toDouble();
    s.zramUsedMb = SensorReading::fromMap(map.value("zramUsedMb").toMap());
    s.zramOrigMb = SensorReading::fromMap(map.value("zramOrigMb").toMap());
    s.swapUsedMb = SensorReading::fromMap(map.value("swapUsedMb").toMap());
    s.swapTotalMb = SensorReading::fromMap(map.value("swapTotalMb").toMap());
    s.ramSpec = SensorReading::fromMap(map.value("ramSpec").toMap());
    s.ramSpecText = map.value("ramSpecText").toString();

    s.psiCpuSome10 = SensorReading::fromMap(map.value("psiCpuSome10").toMap());
    s.psiMemSome10 = SensorReading::fromMap(map.value("psiMemSome10").toMap());
    s.psiMemFull10 = SensorReading::fromMap(map.value("psiMemFull10").toMap());
    s.psiIoSome10 = SensorReading::fromMap(map.value("psiIoSome10").toMap());
    s.psiIoFull10 = SensorReading::fromMap(map.value("psiIoFull10").toMap());

    s.primaryDisk = map.value("primaryDisk").toString();
    s.diskReadMbps = SensorReading::fromMap(map.value("diskReadMbps").toMap());
    s.diskWriteMbps = SensorReading::fromMap(map.value("diskWriteMbps").toMap());
    s.diskIops = SensorReading::fromMap(map.value("diskIops").toMap());
    s.diskBusyPct = SensorReading::fromMap(map.value("diskBusyPct").toMap());
    for (const QVariant &v : map.value("disks").toList())
        s.disks.append(DiskDeviceTelemetry::fromMap(v.toMap()));

    s.primaryNic = map.value("primaryNic").toString();
    s.netRxMbps = SensorReading::fromMap(map.value("netRxMbps").toMap());
    s.netTxMbps = SensorReading::fromMap(map.value("netTxMbps").toMap());
    s.netDrops = map.value("netDrops").toLongLong();
    s.netErrors = map.value("netErrors").toLongLong();
    for (const QVariant &v : map.value("netInterfaces").toList())
        s.netInterfaces.append(NetInterfaceTelemetry::fromMap(v.toMap()));

    s.cpuPowerW = SensorReading::fromMap(map.value("cpuPowerW").toMap());
    s.batteryPowerW = SensorReading::fromMap(map.value("batteryPowerW").toMap());
    s.batteryPct = SensorReading::fromMap(map.value("batteryPct").toMap());
    s.batteryHealthPct = SensorReading::fromMap(map.value("batteryHealthPct").toMap());
    s.batteryCycles = map.value("batteryCycles", -1).toInt();
    s.batteryStatus = map.value("batteryStatus").toString();
    s.cpuTempC = SensorReading::fromMap(map.value("cpuTempC").toMap());
    s.fanRpm = SensorReading::fromMap(map.value("fanRpm").toMap());
    for (const QVariant &v : map.value("thermals").toList())
        s.thermals.append(ThermalSensorTelemetry::fromMap(v.toMap()));
    for (const QVariant &v : map.value("fans").toList())
        s.fans.append(FanSensorTelemetry::fromMap(v.toMap()));

    s.selfMonitorEnabled = map.value("selfMonitorEnabled", true).toBool();
    s.selfCpuPct = SensorReading::fromMap(map.value("selfCpuPct").toMap());
    s.selfRssMb = SensorReading::fromMap(map.value("selfRssMb").toMap());
    s.collectMs = map.value("collectMs").toDouble();

    for (const QVariant &v : map.value("topProcesses").toList())
        s.topProcesses.append(ProcessBrief::fromMap(v.toMap()));
    s.spikeTags = map.value("spikeTags").toStringList();
    return s;
}

TelemetryCollector::TelemetryCollector(TelemetryPaths paths)
    : m_paths(std::move(paths)) {}

QList<int> TelemetryCollector::parseCpuList(const QString &listText) {
    QList<int> ids;
    for (const QString &part : listText.trimmed().split(',', Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        const qsizetype dash = trimmed.indexOf('-');
        if (dash < 0) {
            bool ok = false;
            const int id = trimmed.toInt(&ok);
            if (ok)
                ids.append(id);
        } else {
            bool okA = false, okB = false;
            const int a = trimmed.left(dash).toInt(&okA);
            const int b = trimmed.mid(dash + 1).toInt(&okB);
            if (okA && okB && b >= a && (b - a) <= 4096) {
                for (int i = a; i <= b; ++i)
                    ids.append(i);
            }
        }
    }
    return ids;
}

bool TelemetryCollector::parseDrmFdInfo(const QString &text, QString *driverOut, QString *clientIdOut,
                                        double *vramMbOut, double *gttMbOut, quint64 *engineNsOut) {
    QString driver, clientId;
    double vramMb = 0.0, gttMb = 0.0;
    quint64 engineNs = 0;

    for (const QString &line : text.split('\n', Qt::SkipEmptyParts)) {
        const qsizetype colon = line.indexOf(':');
        if (colon < 0)
            continue;
        const QString key = line.left(colon).trimmed();
        const QString val = line.mid(colon + 1).trimmed();

        if (key == "drm-driver") {
            driver = val;
        } else if (key == "drm-client-id") {
            clientId = val;
        } else if (key == "drm-memory-vram" || key == "drm-resident-vram") {
            vramMb = qMax(vramMb, parseFdInfoSizeMb(val));
        } else if (key == "drm-memory-gtt" || key == "drm-resident-gtt") {
            gttMb = qMax(gttMb, parseFdInfoSizeMb(val));
        } else if (key == "drm-engine-gfx" || key == "drm-engine-render" || key == "drm-engine-compute") {
            const QString numStr = val.section(' ', 0, 0);
            bool ok = false;
            const quint64 ns = numStr.toULongLong(&ok);
            if (ok)
                engineNs += ns;
        }
    }

    if (driver.isEmpty())
        return false;
    if (driverOut) *driverOut = driver;
    if (clientIdOut) *clientIdOut = clientId;
    if (vramMbOut) *vramMbOut = vramMb;
    if (gttMbOut) *gttMbOut = gttMb;
    if (engineNsOut) *engineNsOut = engineNs;
    return true;
}

QString TelemetryCollector::parseSmbiosMemorySpec(const QByteArray &dmiBytes, double *configuredMtPerSec) {
    if (dmiBytes.size() < 4)
        return {};
    int dimmCount = 0;
    quint64 totalMb = 0;
    quint16 maxSpeed = 0;
    QString memType;

    const auto *data = reinterpret_cast<const quint8 *>(dmiBytes.constData());
    const qsizetype len = dmiBytes.size();
    qsizetype pos = 0;

    while (pos + 4 <= len) {
        const quint8 type = data[pos];
        const quint8 structLen = data[pos + 1];
        if (structLen < 4 || pos + structLen > len)
            break;

        if (type == 17 && structLen >= 0x17) {
            const quint16 sizeWord = static_cast<quint16>(data[pos + 0x0C])
                                     | (static_cast<quint16>(data[pos + 0x0D]) << 8);
            quint64 sizeMb = 0;
            if (sizeWord == 0x7FFF && structLen >= 0x20) {
                const quint32 extSize = static_cast<quint32>(data[pos + 0x1C])
                                        | (static_cast<quint32>(data[pos + 0x1D]) << 8)
                                        | (static_cast<quint32>(data[pos + 0x1E]) << 16)
                                        | (static_cast<quint32>(data[pos + 0x1F]) << 24);
                sizeMb = extSize & 0x7FFFFFFFu;
            } else if (sizeWord != 0 && sizeWord != 0xFFFF) {
                sizeMb = (sizeWord & 0x8000u) ? (sizeWord & 0x7FFFu) / 1024u : sizeWord;
            }

            if (sizeMb > 0) {
                ++dimmCount;
                totalMb += sizeMb;
                const QString tName = smbiosMemoryTypeName(data[pos + 0x12]);
                if (!tName.isEmpty() && memType.isEmpty())
                    memType = tName;

                quint16 speed = static_cast<quint16>(data[pos + 0x15])
                                | (static_cast<quint16>(data[pos + 0x16]) << 8);
                if (structLen >= 0x56) {
                    const quint16 confSpeed = static_cast<quint16>(data[pos + 0x54])
                                              | (static_cast<quint16>(data[pos + 0x55]) << 8);
                    if (confSpeed > 0 && confSpeed < 65535)
                        speed = confSpeed;
                } else if (structLen >= 0x22) {
                    const quint16 confSpeed = static_cast<quint16>(data[pos + 0x20])
                                              | (static_cast<quint16>(data[pos + 0x21]) << 8);
                    if (confSpeed > 0 && confSpeed < 65535)
                        speed = confSpeed;
                }
                if (speed > maxSpeed && speed < 65535)
                    maxSpeed = speed;
            }
        }

        qsizetype strPos = pos + structLen;
        while (strPos + 1 < len && !(data[strPos] == 0 && data[strPos + 1] == 0))
            ++strPos;
        if (strPos + 1 >= len)
            break;
        pos = strPos + 2;
        if (type == 127)
            break;
    }

    if (dimmCount == 0)
        return {};
    if (configuredMtPerSec)
        *configuredMtPerSec = static_cast<double>(maxSpeed);

    const double totalGib = static_cast<double>(totalMb) / 1024.0;
    QStringList parts;
    if (!memType.isEmpty())
        parts << memType;
    parts << QString("%1x %2 GiB").arg(dimmCount).arg(QString::number(totalGib / dimmCount, 'f', 0));
    if (maxSpeed > 0)
        parts << QString("%1 MT/s").arg(maxSpeed);
    return parts.join(" · ");
}

void TelemetryCollector::ensureStaticTopology() {
    if (m_topologyLoaded)
        return;
    m_topologyLoaded = true;

    QString cpuInfo;
    if (readText(m_paths.procRoot + "/cpuinfo", cpuInfo, 512 * 1024) == ReadStatus::Ok) {
        for (const QString &line : cpuInfo.split('\n')) {
            if (line.startsWith("model name")) {
                m_cpuModel = line.section(':', 1).trimmed();
                break;
            }
        }
    }

    QSet<int> pCores;
    QSet<int> eCores;
    QString rawList;
    if (readText(m_paths.sysRoot + "/devices/cpu_core/cpus", rawList, 4096) == ReadStatus::Ok) {
        for (int id : parseCpuList(rawList))
            pCores.insert(id);
    }
    if (readText(m_paths.sysRoot + "/devices/cpu_atom/cpus", rawList, 4096) == ReadStatus::Ok) {
        for (int id : parseCpuList(rawList))
            eCores.insert(id);
    }

    const QDir cpuDir(m_paths.sysRoot + "/devices/system/cpu");
    const QStringList cpuEntries = cpuDir.entryList({"cpu[0-9]*"}, QDir::Dirs, QDir::Name);
    QSet<QPair<int, int>> physicalPairs;
    QSet<int> numaSet;
    QHash<int, quint64> maxFreqs;
    quint64 highestMaxFreq = 0;
    quint64 lowestMaxFreq = UINT64_MAX;

    for (const QString &entry : cpuEntries) {
        bool ok = false;
        const int cpuId = entry.mid(3).toInt(&ok);
        if (!ok)
            continue;
        const QString base = cpuDir.filePath(entry);
        quint64 pkg = 0, cid = static_cast<quint64>(cpuId);
        readUInt64(base + "/topology/physical_package_id", pkg);
        readUInt64(base + "/topology/core_id", cid);
        m_corePhysicalPkg.insert(cpuId, static_cast<int>(pkg));
        m_coreIdMap.insert(cpuId, static_cast<int>(cid));
        physicalPairs.insert({static_cast<int>(pkg), static_cast<int>(cid)});

        int nodeId = 0;
        const QStringList nodes = QDir(base).entryList({"node[0-9]*"}, QDir::Dirs);
        if (!nodes.isEmpty())
            nodeId = nodes.first().mid(4).toInt();
        m_coreNumaMap.insert(cpuId, nodeId);
        numaSet.insert(nodeId);

        QString coreTypeText;
        if (readText(base + "/topology/core_type", coreTypeText, 64) == ReadStatus::Ok) {
            const QString lower = coreTypeText.trimmed().toLower();
            if (lower.contains("core") || lower == "p")
                pCores.insert(cpuId);
            else if (lower.contains("atom") || lower == "e")
                eCores.insert(cpuId);
        }

        quint64 maxKHz = 0;
        if (readUInt64(base + "/cpufreq/cpuinfo_max_freq", maxKHz) == ReadStatus::Ok && maxKHz > 0) {
            maxFreqs.insert(cpuId, maxKHz);
            highestMaxFreq = qMax(highestMaxFreq, maxKHz);
            lowestMaxFreq = qMin(lowestMaxFreq, maxKHz);
        }
    }

    if (pCores.isEmpty() && eCores.isEmpty() && highestMaxFreq > 0 && lowestMaxFreq < UINT64_MAX
        && highestMaxFreq > lowestMaxFreq * 115 / 100) {
        const quint64 midpoint = (highestMaxFreq + lowestMaxFreq) / 2;
        for (auto it = maxFreqs.begin(); it != maxFreqs.end(); ++it) {
            if (it.value() >= midpoint)
                pCores.insert(it.key());
            else
                eCores.insert(it.key());
        }
    }

    for (const QString &entry : cpuEntries) {
        bool ok = false;
        const int cpuId = entry.mid(3).toInt(&ok);
        if (!ok)
            continue;
        if (pCores.contains(cpuId))
            m_coreTypes.insert(cpuId, "P");
        else if (eCores.contains(cpuId))
            m_coreTypes.insert(cpuId, "E");
        else
            m_coreTypes.insert(cpuId, "Core");
    }

    m_physicalCores = physicalPairs.isEmpty() ? cpuEntries.size() : physicalPairs.size();
    m_numaNodes = qMax(1, numaSet.size());
}

void TelemetryCollector::collectCpu(TelemetrySample &out, double dtSec) {
    out.cpuModel = m_cpuModel;
    out.physicalCoreCount = m_physicalCores;
    out.numaNodeCount = m_numaNodes;

    QString gov;
    if (readText(m_paths.sysRoot + "/devices/system/cpu/cpu0/cpufreq/scaling_governor", gov, 64) == ReadStatus::Ok)
        out.cpuGovernor = gov.trimmed();

    QString loadavg;
    if (readText(m_paths.procRoot + "/loadavg", loadavg, 128) == ReadStatus::Ok) {
        const QStringList cols = loadavg.trimmed().split(' ', Qt::SkipEmptyParts);
        if (cols.size() >= 3) {
            out.load1 = cols[0].toDouble();
            out.load5 = cols[1].toDouble();
            out.load15 = cols[2].toDouble();
        }
    }

    QString statText;
    const ReadStatus st = readText(m_paths.procRoot + "/stat", statText, 256 * 1024);
    if (st != ReadStatus::Ok) {
        out.cpuTotal = makeFromStatus(st, "%", "/proc/stat missing", "/proc/stat restricted");
        return;
    }

    auto parseLine = [](const QStringList &cols) {
        CpuJiffies j;
        if (cols.size() > 1) j.user = cols[1].toULongLong();
        if (cols.size() > 2) j.nice = cols[2].toULongLong();
        if (cols.size() > 3) j.system = cols[3].toULongLong();
        if (cols.size() > 4) j.idle = cols[4].toULongLong();
        if (cols.size() > 5) j.iowait = cols[5].toULongLong();
        if (cols.size() > 6) j.irq = cols[6].toULongLong();
        if (cols.size() > 7) j.softirq = cols[7].toULongLong();
        if (cols.size() > 8) j.steal = cols[8].toULongLong();
        return j;
    };

    double pSum = 0.0, eSum = 0.0;
    int pCount = 0, eCount = 0;

    for (const QString &line : statText.split('\n', Qt::SkipEmptyParts)) {
        if (line.startsWith("ctxt ")) {
            const quint64 cur = line.section(' ', 1, 1).toULongLong();
            if (m_hasPrevSample && dtSec > 0.05 && cur >= m_prevCtxt)
                out.ctxSwitchesPerSec = static_cast<double>(cur - m_prevCtxt) / dtSec;
            m_prevCtxt = cur;
            continue;
        }
        if (line.startsWith("intr ")) {
            const quint64 cur = line.section(' ', 1, 1).toULongLong();
            if (m_hasPrevSample && dtSec > 0.05 && cur >= m_prevIntr)
                out.interruptsPerSec = static_cast<double>(cur - m_prevIntr) / dtSec;
            m_prevIntr = cur;
            continue;
        }
        if (!line.startsWith("cpu"))
            continue;
        const QStringList cols = line.split(' ', Qt::SkipEmptyParts);
        if (cols.isEmpty())
            continue;

        if (cols[0] == "cpu") {
            const CpuJiffies cur = parseLine(cols);
            if (m_hasPrevSample) {
                const quint64 dTotal = cur.total() >= m_prevTotalCpu.total() ? cur.total() - m_prevTotalCpu.total() : 0;
                const quint64 dIdle = cur.idleAll() >= m_prevTotalCpu.idleAll() ? cur.idleAll() - m_prevTotalCpu.idleAll() : 0;
                m_lastTotalCpuDelta = dTotal;
                if (dTotal > 0) {
                    const double busy = static_cast<double>(dTotal - qMin(dIdle, dTotal)) * 100.0 / static_cast<double>(dTotal);
                    const double usr = static_cast<double>((cur.user + cur.nice) - (m_prevTotalCpu.user + m_prevTotalCpu.nice))
                                       * 100.0 / static_cast<double>(dTotal);
                    const double sys = static_cast<double>((cur.system + cur.irq + cur.softirq)
                                                           - (m_prevTotalCpu.system + m_prevTotalCpu.irq + m_prevTotalCpu.softirq))
                                       * 100.0 / static_cast<double>(dTotal);
                    const double iow = static_cast<double>(cur.iowait - m_prevTotalCpu.iowait) * 100.0 / static_cast<double>(dTotal);
                    out.cpuTotal = {qBound(0.0, busy, 100.0), SensorState::Measured, "%", "/proc/stat"};
                    out.cpuUserPct = qBound(0.0, usr, 100.0);
                    out.cpuSysPct = qBound(0.0, sys, 100.0);
                    out.cpuIowaitPct = qBound(0.0, iow, 100.0);
                } else {
                    out.cpuTotal = {0.0, SensorState::Measured, "%", "/proc/stat"};
                }
            } else {
                out.cpuTotal = {0.0, SensorState::Unavailable, "%", "Warming up baseline"};
            }
            m_prevTotalCpu = cur;
        } else {
            bool ok = false;
            const int cpuId = cols[0].mid(3).toInt(&ok);
            if (!ok)
                continue;
            const CpuJiffies cur = parseLine(cols);
            double usage = 0.0;
            if (m_hasPrevSample && m_prevPerCoreCpu.contains(cpuId)) {
                const CpuJiffies prev = m_prevPerCoreCpu.value(cpuId);
                const quint64 dTotal = cur.total() >= prev.total() ? cur.total() - prev.total() : 0;
                const quint64 dIdle = cur.idleAll() >= prev.idleAll() ? cur.idleAll() - prev.idleAll() : 0;
                if (dTotal > 0)
                    usage = qBound(0.0, static_cast<double>(dTotal - qMin(dIdle, dTotal)) * 100.0 / static_cast<double>(dTotal), 100.0);
            }
            m_prevPerCoreCpu.insert(cpuId, cur);

            CpuCoreTelemetry c;
            c.id = cpuId;
            c.physicalPackage = m_corePhysicalPkg.value(cpuId, 0);
            c.coreId = m_coreIdMap.value(cpuId, cpuId);
            c.numaNode = m_coreNumaMap.value(cpuId, 0);
            c.coreType = m_coreTypes.value(cpuId, "Core");
            c.usagePct = usage;

            quint64 curKHz = 0;
            if (readUInt64(m_paths.sysRoot + QString("/devices/system/cpu/cpu%1/cpufreq/scaling_cur_freq").arg(cpuId), curKHz) == ReadStatus::Ok)
                c.freqMhz = static_cast<double>(curKHz) / 1000.0;

            out.cores.append(c);
            if (c.coreType == "P") {
                pSum += usage;
                ++pCount;
            } else if (c.coreType == "E") {
                eSum += usage;
                ++eCount;
            }
        }
    }

    out.totalCoreCount = out.cores.size();
    out.pCoreCount = pCount;
    out.eCoreCount = eCount;
    if (pCount > 0 && m_hasPrevSample)
        out.pCoreAvg = {pSum / pCount, SensorState::Measured, "%", "P-cores"};
    else
        out.pCoreAvg = {0.0, SensorState::Unavailable, "%", pCount == 0 ? "Homogeneous cores" : "Warming up"};

    if (eCount > 0 && m_hasPrevSample)
        out.eCoreAvg = {eSum / eCount, SensorState::Measured, "%", "E-cores"};
    else
        out.eCoreAvg = {0.0, SensorState::Unavailable, "%", eCount == 0 ? "No E-cores" : "Warming up"};
}

void TelemetryCollector::collectMemory(TelemetrySample &out) {
    QString memText;
    const ReadStatus st = readText(m_paths.procRoot + "/meminfo", memText, 64 * 1024);
    if (st != ReadStatus::Ok) {
        out.ramUsedMb = makeFromStatus(st, "MiB", "/proc/meminfo missing", "/proc/meminfo restricted");
        out.ramTotalMb = out.ramUsedMb;
        return;
    }

    QHash<QString, quint64> kb;
    for (const QString &line : memText.split('\n', Qt::SkipEmptyParts)) {
        const qsizetype colon = line.indexOf(':');
        if (colon < 0)
            continue;
        const QString key = line.left(colon).trimmed();
        const QString valStr = line.mid(colon + 1).trimmed().section(' ', 0, 0);
        bool ok = false;
        const quint64 v = valStr.toULongLong(&ok);
        if (ok)
            kb.insert(key, v);
    }

    const double totalMb = static_cast<double>(kb.value("MemTotal")) / 1024.0;
    const double availMb = kb.contains("MemAvailable")
                               ? static_cast<double>(kb.value("MemAvailable")) / 1024.0
                               : static_cast<double>(kb.value("MemFree") + kb.value("Buffers") + kb.value("Cached")) / 1024.0;
    const double usedMb = qMax(0.0, totalMb - availMb);

    out.ramTotalMb = {totalMb, SensorState::Measured, "MiB", "/proc/meminfo"};
    out.ramAvailableMb = {availMb, SensorState::Measured, "MiB", "/proc/meminfo"};
    out.ramUsedMb = {usedMb, SensorState::Measured, "MiB", "/proc/meminfo"};

    out.memActiveAnonMb = static_cast<double>(kb.value("AnonPages", kb.value("Active(anon)"))) / 1024.0;
    out.memFileCacheMb = static_cast<double>(kb.value("Cached")) / 1024.0;
    out.memSlabMb = static_cast<double>(kb.value("Slab")) / 1024.0;
    out.memBuffersMb = static_cast<double>(kb.value("Buffers")) / 1024.0;
    out.memDirtyMb = static_cast<double>(kb.value("Dirty")) / 1024.0;
    out.memWritebackMb = static_cast<double>(kb.value("Writeback")) / 1024.0;

    const double swapTotalMb = static_cast<double>(kb.value("SwapTotal")) / 1024.0;
    const double swapFreeMb = static_cast<double>(kb.value("SwapFree")) / 1024.0;
    if (swapTotalMb > 0.0) {
        out.swapTotalMb = {swapTotalMb, SensorState::Measured, "MiB", "/proc/meminfo"};
        out.swapUsedMb = {qMax(0.0, swapTotalMb - swapFreeMb), SensorState::Measured, "MiB", "/proc/meminfo"};
    } else {
        out.swapTotalMb = {0.0, SensorState::Unavailable, "MiB", "No swap configured"};
        out.swapUsedMb = out.swapTotalMb;
    }

    const QDir blockDir(m_paths.sysRoot + "/block");
    const QStringList zrams = blockDir.entryList({"zram*"}, QDir::Dirs);
    quint64 zramOrig = 0, zramCompr = 0;
    bool foundZram = false;
    for (const QString &z : zrams) {
        QString mmStat;
        if (readText(blockDir.filePath(z + "/mm_stat"), mmStat, 1024) == ReadStatus::Ok) {
            const QStringList cols = mmStat.trimmed().split(' ', Qt::SkipEmptyParts);
            if (cols.size() >= 3) {
                zramOrig += cols[0].toULongLong();
                zramCompr += cols[2].toULongLong();
                foundZram = true;
            }
        }
    }
    if (foundZram) {
        out.zramOrigMb = {static_cast<double>(zramOrig) / (1024.0 * 1024.0), SensorState::Measured, "MiB", "zram mm_stat"};
        out.zramUsedMb = {static_cast<double>(zramCompr) / (1024.0 * 1024.0), SensorState::Measured, "MiB", "zram mm_stat"};
    } else if (kb.contains("Zswapped") && kb.value("Zswapped") > 0) {
        out.zramOrigMb = {static_cast<double>(kb.value("Zswapped")) / 1024.0, SensorState::Measured, "MiB", "zswap"};
        out.zramUsedMb = {static_cast<double>(kb.value("Zswap")) / 1024.0, SensorState::Measured, "MiB", "zswap"};
    } else {
        out.zramUsedMb = {0.0, SensorState::Unavailable, "MiB", "No active zRAM/zswap"};
        out.zramOrigMb = out.zramUsedMb;
    }

    QByteArray dmiBytes;
    const ReadStatus dmiSt = readBytes(m_paths.sysRoot + "/firmware/dmi/tables/DMI", dmiBytes, 128 * 1024);
    if (dmiSt == ReadStatus::Ok) {
        double mt = 0.0;
        const QString spec = parseSmbiosMemorySpec(dmiBytes, &mt);
        if (!spec.isEmpty()) {
            out.ramSpec = {mt, SensorState::Measured, "MT/s", spec};
            out.ramSpecText = spec;
        } else {
            out.ramSpec = {0.0, SensorState::Unavailable, "MT/s", "No SMBIOS Type 17 records"};
        }
    } else {
        out.ramSpec = makeFromStatus(dmiSt, "MT/s", "SMBIOS DMI unavailable",
                                     "Restricted (enable sensor access for RAM specs)");
    }
}

void TelemetryCollector::collectPsi(TelemetrySample &out) {
    auto readPsi = [&](const QString &file, SensorReading &someOut, SensorReading *fullOut) {
        QString text;
        const ReadStatus st = readText(m_paths.procRoot + "/pressure/" + file, text, 1024);
        if (st != ReadStatus::Ok) {
            someOut = makeFromStatus(st, "%", "PSI disabled in kernel", "PSI restricted");
            if (fullOut)
                *fullOut = someOut;
            return;
        }
        for (const QString &line : text.split('\n', Qt::SkipEmptyParts)) {
            double avg10 = 0.0;
            if (line.startsWith("some ") && parsePsiLine(line, avg10))
                someOut = {avg10, SensorState::Measured, "%", "/proc/pressure/" + file};
            else if (fullOut && line.startsWith("full ") && parsePsiLine(line, avg10))
                *fullOut = {avg10, SensorState::Measured, "%", "/proc/pressure/" + file};
        }
    };

    readPsi("cpu", out.psiCpuSome10, nullptr);
    readPsi("memory", out.psiMemSome10, &out.psiMemFull10);
    readPsi("io", out.psiIoSome10, &out.psiIoFull10);
}

void TelemetryCollector::collectDisk(TelemetrySample &out, double dtSec) {
    QString text;
    const ReadStatus st = readText(m_paths.procRoot + "/diskstats", text, 128 * 1024);
    if (st != ReadStatus::Ok) {
        out.diskReadMbps = makeFromStatus(st, "MB/s", "/proc/diskstats missing", "/proc/diskstats restricted");
        out.diskWriteMbps = out.diskReadMbps;
        out.diskIops = makeFromStatus(st, "IOPS", "/proc/diskstats missing", "/proc/diskstats restricted");
        out.diskBusyPct = makeFromStatus(st, "%", "/proc/diskstats missing", "/proc/diskstats restricted");
        return;
    }

    double totalReadMbps = 0.0, totalWriteMbps = 0.0, totalIops = 0.0, maxBusyPct = 0.0;
    QString busiestDev;
    double busiestScore = -1.0;
    QHash<QString, DiskSnapshot> nextDisks;

    for (const QString &line : text.split('\n', Qt::SkipEmptyParts)) {
        const QStringList cols = line.split(' ', Qt::SkipEmptyParts);
        if (cols.size() < 14)
            continue;
        const QString dev = cols[2];
        if (isVirtualBlockDevice(dev) || isPartitionName(m_paths.sysRoot, dev))
            continue;

        DiskSnapshot cur;
        cur.reads = cols[3].toULongLong();
        cur.readSectors = cols[5].toULongLong();
        cur.writes = cols[7].toULongLong();
        cur.writeSectors = cols[9].toULongLong();
        cur.ioMs = cols[12].toULongLong();
        nextDisks.insert(dev, cur);

        DiskDeviceTelemetry dtDev;
        dtDev.name = dev;
        QString sched;
        if (readText(m_paths.sysRoot + "/block/" + dev + "/queue/scheduler", sched, 128) == ReadStatus::Ok)
            dtDev.scheduler = parseActiveScheduler(sched);

        if (m_hasPrevSample && dtSec > 0.05 && m_prevDisks.contains(dev)) {
            const DiskSnapshot prev = m_prevDisks.value(dev);
            const quint64 dReadSec = cur.readSectors >= prev.readSectors ? cur.readSectors - prev.readSectors : 0;
            const quint64 dWriteSec = cur.writeSectors >= prev.writeSectors ? cur.writeSectors - prev.writeSectors : 0;
            const quint64 dIo = (cur.reads >= prev.reads ? cur.reads - prev.reads : 0)
                                + (cur.writes >= prev.writes ? cur.writes - prev.writes : 0);
            const quint64 dIoMs = cur.ioMs >= prev.ioMs ? cur.ioMs - prev.ioMs : 0;

            dtDev.readMbps = (static_cast<double>(dReadSec) * 512.0) / (1024.0 * 1024.0 * dtSec);
            dtDev.writeMbps = (static_cast<double>(dWriteSec) * 512.0) / (1024.0 * 1024.0 * dtSec);
            dtDev.iops = static_cast<double>(dIo) / dtSec;
            dtDev.busyPct = qBound(0.0, static_cast<double>(dIoMs) * 100.0 / (dtSec * 1000.0), 100.0);

            totalReadMbps += dtDev.readMbps;
            totalWriteMbps += dtDev.writeMbps;
            totalIops += dtDev.iops;
            maxBusyPct = qMax(maxBusyPct, dtDev.busyPct);

            const double score = dtDev.readMbps + dtDev.writeMbps + (dtDev.busyPct * 0.1);
            if (score > busiestScore || (busiestDev.isEmpty() && cur.reads + cur.writes > 0)) {
                busiestScore = score;
                busiestDev = dev;
            }
        } else if (busiestDev.isEmpty()) {
            busiestDev = dev;
        }
        out.disks.append(dtDev);
    }

    m_prevDisks = nextDisks;
    out.primaryDisk = busiestDev.isEmpty() ? "nvme0n1" : busiestDev;
    if (m_hasPrevSample && dtSec > 0.05) {
        out.diskReadMbps = {totalReadMbps, SensorState::Measured, "MB/s", out.primaryDisk};
        out.diskWriteMbps = {totalWriteMbps, SensorState::Measured, "MB/s", out.primaryDisk};
        out.diskIops = {totalIops, SensorState::Measured, "IOPS", out.primaryDisk};
        out.diskBusyPct = {maxBusyPct, SensorState::Measured, "%", out.primaryDisk};
    } else {
        out.diskReadMbps = {0.0, SensorState::Unavailable, "MB/s", "Warming up baseline"};
        out.diskWriteMbps = out.diskReadMbps;
        out.diskIops = {0.0, SensorState::Unavailable, "IOPS", "Warming up baseline"};
        out.diskBusyPct = {0.0, SensorState::Unavailable, "%", "Warming up baseline"};
    }
}

void TelemetryCollector::collectNetwork(TelemetrySample &out, double dtSec) {
    QString text;
    const ReadStatus st = readText(m_paths.procRoot + "/net/dev", text, 64 * 1024);
    if (st != ReadStatus::Ok) {
        out.netRxMbps = makeFromStatus(st, "Mbps", "/proc/net/dev missing", "/proc/net/dev restricted");
        out.netTxMbps = out.netRxMbps;
        return;
    }

    double totalRxMbps = 0.0, totalTxMbps = 0.0;
    qint64 totalDrops = 0, totalErrs = 0;
    QString busiestNic;
    double busiestScore = -1.0;
    QHash<QString, NetSnapshot> nextNets;

    const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
    for (int i = 2; i < lines.size(); ++i) {
        const qsizetype colon = lines[i].indexOf(':');
        if (colon < 0)
            continue;
        const QString iface = lines[i].left(colon).trimmed();
        if (iface == "lo")
            continue;
        const QStringList cols = lines[i].mid(colon + 1).split(' ', Qt::SkipEmptyParts);
        if (cols.size() < 12)
            continue;

        NetSnapshot cur;
        cur.rxBytes = cols[0].toULongLong();
        cur.errs = cols[2].toLongLong() + cols[10].toLongLong();
        cur.drops = cols[3].toLongLong() + cols[11].toLongLong();
        cur.txBytes = cols[8].toULongLong();
        nextNets.insert(iface, cur);

        totalDrops += cur.drops;
        totalErrs += cur.errs;

        NetInterfaceTelemetry nif;
        nif.name = iface;
        nif.drops = cur.drops;
        nif.errors = cur.errs;
        QString op;
        if (readText(m_paths.sysRoot + "/class/net/" + iface + "/operstate", op, 32) == ReadStatus::Ok)
            nif.operstate = op.trimmed();
        double spd = -1.0;
        if (readDouble(m_paths.sysRoot + "/class/net/" + iface + "/speed", spd) == ReadStatus::Ok && spd > 0.0)
            nif.linkSpeedMbps = static_cast<int>(spd);

        if (m_hasPrevSample && dtSec > 0.05 && m_prevNets.contains(iface)) {
            const NetSnapshot prev = m_prevNets.value(iface);
            const quint64 dRx = cur.rxBytes >= prev.rxBytes ? cur.rxBytes - prev.rxBytes : 0;
            const quint64 dTx = cur.txBytes >= prev.txBytes ? cur.txBytes - prev.txBytes : 0;
            nif.rxMbps = static_cast<double>(dRx) * 8.0 / (1000.0 * 1000.0 * dtSec);
            nif.txMbps = static_cast<double>(dTx) * 8.0 / (1000.0 * 1000.0 * dtSec);
            totalRxMbps += nif.rxMbps;
            totalTxMbps += nif.txMbps;
            if (nif.rxMbps + nif.txMbps > busiestScore || (busiestNic.isEmpty() && (cur.rxBytes + cur.txBytes) > 0)) {
                busiestScore = nif.rxMbps + nif.txMbps;
                busiestNic = iface;
            }
        } else if (busiestNic.isEmpty() && (cur.rxBytes + cur.txBytes) > 0) {
            busiestNic = iface;
        }
        out.netInterfaces.append(nif);
    }

    m_prevNets = nextNets;
    out.primaryNic = busiestNic.isEmpty() ? "none" : busiestNic;
    out.netDrops = totalDrops;
    out.netErrors = totalErrs;

    if (m_hasPrevSample && dtSec > 0.05) {
        out.netRxMbps = {totalRxMbps, SensorState::Measured, "Mbps", out.primaryNic};
        out.netTxMbps = {totalTxMbps, SensorState::Measured, "Mbps", out.primaryNic};
    } else {
        out.netRxMbps = {0.0, SensorState::Unavailable, "Mbps", "Warming up baseline"};
        out.netTxMbps = out.netRxMbps;
    }
}

void TelemetryCollector::collectGpuClients(TelemetrySample &out, double dtSec) {
    const QDir procDir(m_paths.procRoot);
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    const uid_t myUid = ::getuid();
    QHash<QString, quint64> nextEngineNs;

    for (const QString &entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 0)
            continue;
        const QString base = procDir.filePath(entry);
        if (QFileInfo(base).ownerId() != myUid)
            continue;

        const QDir fdDir(base + "/fd");
        const QFileInfoList fds = fdDir.entryInfoList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
        QSet<QString> seenClients;
        double totalVram = 0.0, totalGtt = 0.0;
        quint64 totalEngineNs = 0;
        QString drv;

        for (const QFileInfo &fi : fds) {
            char linkBuf[256];
            const ssize_t n = ::readlink(fi.filePath().toUtf8().constData(), linkBuf, sizeof(linkBuf) - 1);
            if (n <= 0)
                continue;
            linkBuf[n] = '\0';
            const QString target = QString::fromUtf8(linkBuf);
            if (!target.startsWith("/dev/dri/"))
                continue;

            QString fdInfoText;
            if (readText(base + "/fdinfo/" + fi.fileName(), fdInfoText, 8192) != ReadStatus::Ok)
                continue;
            QString d, cid;
            double vMb = 0.0, gMb = 0.0;
            quint64 eng = 0;
            if (!parseDrmFdInfo(fdInfoText, &d, &cid, &vMb, &gMb, &eng))
                continue;
            const QString key = cid.isEmpty() ? fi.fileName() : cid;
            if (seenClients.contains(key))
                continue;
            seenClients.insert(key);
            drv = d;
            totalVram += vMb;
            totalGtt += gMb;
            totalEngineNs += eng;
        }

        if (seenClients.isEmpty())
            continue;

        QString comm;
        readText(base + "/comm", comm, 64);
        const QString procKey = QString("%1:%2").arg(pid).arg(comm.trimmed());
        nextEngineNs.insert(procKey, totalEngineNs);
        double engPct = 0.0;
        if (dtSec > 0.05 && m_prevGpuEngineNs.contains(procKey) && totalEngineNs >= m_prevGpuEngineNs.value(procKey)) {
            const quint64 dNs = totalEngineNs - m_prevGpuEngineNs.value(procKey);
            engPct = qBound(0.0, (static_cast<double>(dNs) / (dtSec * 1e9)) * 100.0, 100.0);
        }

        if (totalVram > 0.01 || totalGtt > 0.01 || engPct > 0.1) {
            out.gpuClients.append({pid, comm.trimmed(), drv, totalVram, totalGtt, engPct});
        }
    }

    m_prevGpuEngineNs = std::move(nextEngineNs);
    std::sort(out.gpuClients.begin(), out.gpuClients.end(), [](const GpuClientBrief &a, const GpuClientBrief &b) {
        if (a.enginePct != b.enginePct) return a.enginePct > b.enginePct;
        return (a.vramMb + a.gttMb) > (b.vramMb + b.gttMb);
    });
    if (out.gpuClients.size() > 8)
        out.gpuClients.resize(8);
}

void TelemetryCollector::collectGpu(TelemetrySample &out, double dtSec) {
    const QDir drmDir(m_paths.sysRoot + "/class/drm");
    const QStringList cards = drmDir.entryList({"card[0-9]*"}, QDir::Dirs, QDir::Name);
    QString selectedCard;
    QString vendor;
    QString driverName;

    for (const QString &c : cards) {
        if (c.contains('-'))
            continue;
        const QString devPath = drmDir.filePath(c + "/device");
        QString v;
        if (readText(devPath + "/vendor", v, 64) != ReadStatus::Ok)
            continue;
        selectedCard = devPath;
        vendor = v.trimmed().toLower();
        driverName = QFileInfo(devPath + "/driver").symLinkTarget().section('/', -1);
        if (!driverName.isEmpty())
            break;
    }

    if (selectedCard.isEmpty()) {
        out.gpuUtil = {0.0, SensorState::Unavailable, "%", "No DRM GPU found"};
        out.gpuVramUsedMb = {0.0, SensorState::Unavailable, "MiB", "No DRM GPU found"};
        out.gpuVramTotalMb = out.gpuVramUsedMb;
        out.gpuTempC = {0.0, SensorState::Unavailable, "°C", "No DRM GPU found"};
        out.gpuFreqMhz = {0.0, SensorState::Unavailable, "MHz", "No DRM GPU found"};
        out.gpuPowerW = {0.0, SensorState::Unavailable, "W", "No DRM GPU found"};
        return;
    }

    out.gpuDriver = driverName;
    if (vendor == "0x1002")
        out.gpuName = "AMD Radeon (" + (driverName.isEmpty() ? "amdgpu" : driverName) + ")";
    else if (vendor == "0x8086")
        out.gpuName = "Intel Graphics (" + (driverName.isEmpty() ? "i915" : driverName) + ")";
    else if (vendor == "0x10de")
        out.gpuName = "NVIDIA GPU (" + (driverName.isEmpty() ? "nvidia" : driverName) + ")";
    else
        out.gpuName = driverName.isEmpty() ? "DRM GPU" : driverName;

    QString pcieSpd, pcieWidth;
    if (readText(selectedCard + "/current_link_speed", pcieSpd, 64) == ReadStatus::Ok
        && readText(selectedCard + "/current_link_width", pcieWidth, 32) == ReadStatus::Ok) {
        out.gpuPcieLink = QString("%1 x%2").arg(pcieSpd.trimmed(), pcieWidth.trimmed());
    }

    double busy = 0.0;
    const ReadStatus busySt = readDouble(selectedCard + "/gpu_busy_percent", busy);
    if (busySt == ReadStatus::Ok)
        out.gpuUtil = {qBound(0.0, busy, 100.0), SensorState::Measured, "%", "gpu_busy_percent"};
    else
        out.gpuUtil = makeFromStatus(busySt, "%", "GPU busy % unsupported by driver", "GPU busy % restricted");

    quint64 vramUsed = 0, vramTotal = 0;
    const ReadStatus vuSt = readUInt64(selectedCard + "/mem_info_vram_used", vramUsed);
    const ReadStatus vtSt = readUInt64(selectedCard + "/mem_info_vram_total", vramTotal);
    if (vuSt == ReadStatus::Ok && vtSt == ReadStatus::Ok && vramTotal > 0) {
        out.gpuVramUsedMb = {static_cast<double>(vramUsed) / (1024.0 * 1024.0), SensorState::Measured, "MiB", "sysfs VRAM"};
        out.gpuVramTotalMb = {static_cast<double>(vramTotal) / (1024.0 * 1024.0), SensorState::Measured, "MiB", "sysfs VRAM"};
    } else {
        out.gpuVramUsedMb = makeFromStatus(vuSt, "MiB", "VRAM counter unavailable", "VRAM restricted");
        out.gpuVramTotalMb = out.gpuVramUsedMb;
    }

    quint64 gttUsed = 0, gttTotal = 0;
    if (readUInt64(selectedCard + "/mem_info_gtt_used", gttUsed) == ReadStatus::Ok
        && readUInt64(selectedCard + "/mem_info_gtt_total", gttTotal) == ReadStatus::Ok && gttTotal > 0) {
        out.gpuGttUsedMb = {static_cast<double>(gttUsed) / (1024.0 * 1024.0), SensorState::Measured, "MiB", "sysfs GTT"};
        out.gpuGttTotalMb = {static_cast<double>(gttTotal) / (1024.0 * 1024.0), SensorState::Measured, "MiB", "sysfs GTT"};
    }

    const QDir gpuHwmonDir(selectedCard + "/hwmon");
    const QStringList hwmons = gpuHwmonDir.entryList({"hwmon*"}, QDir::Dirs, QDir::Name);
    if (!hwmons.isEmpty()) {
        const QString hw = gpuHwmonDir.filePath(hwmons.first());
        double val = 0.0;
        if (readDouble(hw + "/temp1_input", val) == ReadStatus::Ok)
            out.gpuTempC = {val / 1000.0, SensorState::Measured, "°C", "GPU hwmon"};
        if (readDouble(hw + "/freq1_input", val) == ReadStatus::Ok)
            out.gpuFreqMhz = {val / 1000000.0, SensorState::Measured, "MHz", "GPU sclk"};
        if (readDouble(hw + "/power1_average", val) == ReadStatus::Ok
            || readDouble(hw + "/power1_input", val) == ReadStatus::Ok)
            out.gpuPowerW = {val / 1000000.0, SensorState::Measured, "W", "GPU hwmon"};
        if (readDouble(hw + "/power1_cap", val) == ReadStatus::Ok && val > 0.0)
            out.gpuPowerCapW = {val / 1000000.0, SensorState::Measured, "W", "GPU power cap"};
    }

    if (out.gpuTempC.state == SensorState::Unavailable)
        out.gpuTempC.detail = "No GPU temp sensor";
    if (out.gpuFreqMhz.state == SensorState::Unavailable) {
        double mhz = 0.0;
        if (readDouble(selectedCard + "/gt_cur_freq_mhz", mhz) == ReadStatus::Ok)
            out.gpuFreqMhz = {mhz, SensorState::Measured, "MHz", "i915 gt_cur_freq_mhz"};
        else
            out.gpuFreqMhz.detail = "No GPU clock sensor";
    }
    if (out.gpuPowerW.state == SensorState::Unavailable)
        out.gpuPowerW.detail = "No GPU power sensor";

    if (m_paths.allowExternalProbes && vendor == "0x10de" && driverName == "nvidia"
        && out.gpuUtil.state != SensorState::Measured) {
        const QString smi = QStandardPaths::findExecutable("nvidia-smi");
        if (!smi.isEmpty()) {
            QProcess proc;
            proc.start(smi, {"--query-gpu=name,utilization.gpu,memory.used,memory.total,temperature.gpu,power.draw,clocks.gr",
                             "--format=csv,noheader,nounits"});
            if (proc.waitForFinished(400) && proc.exitCode() == 0) {
                const QStringList parts = QString::fromUtf8(proc.readAllStandardOutput()).trimmed().split('\n').first().split(',');
                if (parts.size() >= 7) {
                    out.gpuName = parts[0].trimmed();
                    bool ok = false;
                    if (double u = parts[1].trimmed().toDouble(&ok); ok)
                        out.gpuUtil = {u, SensorState::Measured, "%", "nvidia-smi"};
                    if (double mu = parts[2].trimmed().toDouble(&ok); ok)
                        out.gpuVramUsedMb = {mu, SensorState::Measured, "MiB", "nvidia-smi"};
                    if (double mt = parts[3].trimmed().toDouble(&ok); ok)
                        out.gpuVramTotalMb = {mt, SensorState::Measured, "MiB", "nvidia-smi"};
                    if (double t = parts[4].trimmed().toDouble(&ok); ok)
                        out.gpuTempC = {t, SensorState::Measured, "°C", "nvidia-smi"};
                    if (double w = parts[5].trimmed().toDouble(&ok); ok)
                        out.gpuPowerW = {w, SensorState::Measured, "W", "nvidia-smi"};
                    if (double f = parts[6].trimmed().toDouble(&ok); ok)
                        out.gpuFreqMhz = {f, SensorState::Measured, "MHz", "nvidia-smi"};
                }
            }
        }
    }

    collectGpuClients(out, dtSec);
}

void TelemetryCollector::collectPowerAndThermals(TelemetrySample &out, double dtSec) {
    const QString raplBase = m_paths.sysRoot + "/class/powercap/intel-rapl:0";
    quint64 energyUj = 0;
    const ReadStatus raplSt = readUInt64(raplBase + "/energy_uj", energyUj);
    if (raplSt == ReadStatus::Ok) {
        if (m_raplMaxUj == 0)
            readUInt64(raplBase + "/max_energy_range_uj", m_raplMaxUj);
        if (m_hasPrevRapl && dtSec > 0.05) {
            const quint64 delta = energyUj >= m_prevRaplUj
                                      ? (energyUj - m_prevRaplUj)
                                      : (m_raplMaxUj > m_prevRaplUj ? (m_raplMaxUj - m_prevRaplUj + energyUj) : 0);
            const double watts = static_cast<double>(delta) / (1000000.0 * dtSec);
            out.cpuPowerW = {watts, SensorState::Measured, "W", "RAPL intel-rapl:0"};
        } else {
            out.cpuPowerW = {0.0, SensorState::Unavailable, "W", "Warming up RAPL delta"};
        }
        m_prevRaplUj = energyUj;
        m_hasPrevRapl = true;
    } else {
        out.cpuPowerW = makeFromStatus(raplSt, "W", "RAPL unavailable",
                                       "Restricted (enable sensor access for CPU watts)");
    }

    const QDir psyDir(m_paths.sysRoot + "/class/power_supply");
    const QStringList bats = psyDir.entryList({"BAT*"}, QDir::Dirs, QDir::Name);
    if (!bats.isEmpty()) {
        const QString bat = psyDir.filePath(bats.first());
        QString status;
        readText(bat + "/status", status, 64);
        out.batteryStatus = status.trimmed();
        double cap = 0.0;
        if (readDouble(bat + "/capacity", cap) == ReadStatus::Ok)
            out.batteryPct = {cap, SensorState::Measured, "%", bats.first()};
        double uw = 0.0;
        if (readDouble(bat + "/power_now", uw) == ReadStatus::Ok)
            out.batteryPowerW = {uw / 1000000.0, SensorState::Measured, "W", out.batteryStatus};
        else
            out.batteryPowerW = {0.0, SensorState::Unavailable, "W", "Battery power_now unavailable"};

        double eFull = 0.0, eDesign = 0.0;
        if (readDouble(bat + "/energy_full", eFull) == ReadStatus::Ok
            && readDouble(bat + "/energy_full_design", eDesign) == ReadStatus::Ok && eDesign > 0.0) {
            out.batteryHealthPct = {qBound(0.0, (eFull / eDesign) * 100.0, 100.0), SensorState::Measured, "%", bats.first()};
        }
        double cycles = 0.0;
        if (readDouble(bat + "/cycle_count", cycles) == ReadStatus::Ok && cycles >= 0.0)
            out.batteryCycles = static_cast<int>(cycles);
    } else {
        out.batteryPct = {0.0, SensorState::Unavailable, "%", "AC desktop (no battery)"};
        out.batteryPowerW = {0.0, SensorState::Unavailable, "W", "AC desktop (no battery)"};
    }

    const QDir hwmonDir(m_paths.sysRoot + "/class/hwmon");
    double bestCpuTemp = -999.0;
    QString cpuTempSource;
    double bestFallbackTemp = -999.0;
    QString fallbackSource;
    double maxFan = -1.0;
    QString fanSource;

    for (const QString &hw : hwmonDir.entryList({"hwmon*"}, QDir::Dirs, QDir::Name)) {
        const QString path = hwmonDir.filePath(hw);
        QString name;
        if (readText(path + "/name", name, 64) != ReadStatus::Ok)
            continue;
        const QString driver = name.trimmed().toLower();
        const bool isCpuDriver = (driver == "k10temp" || driver == "coretemp" || driver == "zenpower" || driver == "cpu_thermal");

        for (const QString &tFile : QDir(path).entryList({"temp*_input"}, QDir::Files, QDir::Name)) {
            double milli = 0.0;
            if (readDouble(path + "/" + tFile, milli) != ReadStatus::Ok || milli <= 0.0 || milli >= 150000.0)
                continue;
            const double c = milli / 1000.0;
            QString lbl;
            const QString labelFile = tFile.left(tFile.size() - 5) + "label";
            readText(path + "/" + labelFile, lbl, 64);
            out.thermals.append({driver, lbl.trimmed().isEmpty() ? tFile.section('_', 0, 0) : lbl.trimmed(), c});

            if (isCpuDriver && c > bestCpuTemp) {
                bestCpuTemp = c;
                cpuTempSource = driver;
            } else if ((driver == "acpitz" || driver == "asus" || driver == "thinkpad") && c > bestFallbackTemp) {
                bestFallbackTemp = c;
                fallbackSource = driver;
            }
        }

        for (const QString &fFile : QDir(path).entryList({"fan*_input"}, QDir::Files, QDir::Name)) {
            double rpm = 0.0;
            if (readDouble(path + "/" + fFile, rpm) == ReadStatus::Ok && rpm >= 0.0) {
                QString lbl;
                const QString labelFile = fFile.left(fFile.size() - 5) + "label";
                readText(path + "/" + labelFile, lbl, 64);
                out.fans.append({driver, lbl.trimmed().isEmpty() ? fFile.section('_', 0, 0) : lbl.trimmed(), rpm});
                if (rpm > maxFan) {
                    maxFan = rpm;
                    fanSource = driver;
                }
            }
        }
    }

    if (bestCpuTemp > -100.0)
        out.cpuTempC = {bestCpuTemp, SensorState::Measured, "°C", cpuTempSource};
    else if (bestFallbackTemp > -100.0)
        out.cpuTempC = {bestFallbackTemp, SensorState::Measured, "°C", fallbackSource};
    else
        out.cpuTempC = {0.0, SensorState::Unavailable, "°C", "No CPU thermal hwmon"};

    if (maxFan >= 0.0)
        out.fanRpm = {maxFan, SensorState::Measured, "RPM", fanSource};
    else
        out.fanRpm = {0.0, SensorState::Unavailable, "RPM", "No fan RPM sensor"};
}

void TelemetryCollector::collectSelfOverhead(TelemetrySample &out, double dtSec) {
    out.selfMonitorEnabled = m_selfMonitorEnabled;
    if (!m_selfMonitorEnabled) {
        out.selfCpuPct = {0.0, SensorState::Unavailable, "%", "Self-monitor disabled"};
        out.selfRssMb = {0.0, SensorState::Unavailable, "MiB", "Self-monitor disabled"};
        return;
    }

    QString statm;
    if (readText(m_paths.procRoot + "/self/statm", statm, 256) == ReadStatus::Ok) {
        const QStringList cols = statm.trimmed().split(' ', Qt::SkipEmptyParts);
        if (cols.size() >= 2) {
            const long pageBytes = sysconf(_SC_PAGESIZE);
            const double rssMb = static_cast<double>(cols[1].toULongLong()) * static_cast<double>(pageBytes) / (1024.0 * 1024.0);
            out.selfRssMb = {rssMb, SensorState::Measured, "MiB", "/proc/self/statm"};
        }
    } else {
        out.selfRssMb = {0.0, SensorState::Unavailable, "MiB", "/proc/self/statm unavailable"};
    }

    QString selfStat;
    if (readText(m_paths.procRoot + "/self/stat", selfStat, 4096) == ReadStatus::Ok) {
        const qsizetype rparen = selfStat.lastIndexOf(')');
        if (rparen > 0) {
            const QStringList fields = selfStat.mid(rparen + 2).split(' ', Qt::SkipEmptyParts);
            if (fields.size() > 12) {
                const quint64 ticks = fields[11].toULongLong() + fields[12].toULongLong();
                const long hz = sysconf(_SC_CLK_TCK);
                if (m_hasPrevSelf && dtSec > 0.05 && hz > 0 && ticks >= m_prevSelfTicks) {
                    const double cpuSec = static_cast<double>(ticks - m_prevSelfTicks) / static_cast<double>(hz);
                    out.selfCpuPct = {qBound(0.0, (cpuSec / dtSec) * 100.0, 100.0), SensorState::Measured, "%", "/proc/self/stat"};
                } else {
                    out.selfCpuPct = {0.0, SensorState::Unavailable, "%", "Warming up self CPU"};
                }
                m_prevSelfTicks = ticks;
                m_hasPrevSelf = true;
            }
        }
    }
}

void TelemetryCollector::collectTopProcesses(TelemetrySample &out, quint64 totalCpuDelta) {
    const QDir procDir(m_paths.procRoot);
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    const long pageBytes = sysconf(_SC_PAGESIZE);
    const int nCores = qMax(1, out.totalCoreCount);

    QList<ProcessBrief> all;
    QHash<qint64, QPair<quint64, quint64>> nextTicks;
    nextTicks.reserve(entries.size());

    for (const QString &entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 0)
            continue;
        QString statLine;
        if (readText(procDir.filePath(entry + "/stat"), statLine, 2048) != ReadStatus::Ok)
            continue;
        const qsizetype lparen = statLine.indexOf('(');
        const qsizetype rparen = statLine.lastIndexOf(')');
        if (lparen < 0 || rparen <= lparen)
            continue;
        const QString name = statLine.mid(lparen + 1, rparen - lparen - 1);
        const QStringList fields = statLine.mid(rparen + 2).split(' ', Qt::SkipEmptyParts);
        if (fields.size() <= 21)
            continue;

        const QString state = fields[0];
        const quint64 ticks = fields[11].toULongLong() + fields[12].toULongLong();
        const quint64 starttime = fields[19].toULongLong();
        const quint64 rssPages = fields[21].toULongLong();
        nextTicks.insert(pid, {starttime, ticks});

        double cpuPct = 0.0;
        if (totalCpuDelta > 0 && m_prevProcTicks.contains(pid)) {
            const auto prev = m_prevProcTicks.value(pid);
            if (prev.first == starttime && ticks >= prev.second) {
                cpuPct = static_cast<double>(ticks - prev.second) * 100.0 * static_cast<double>(nCores)
                         / static_cast<double>(totalCpuDelta);
            }
        }

        ProcessBrief b;
        b.pid = pid;
        b.starttime = starttime;
        b.name = name;
        b.cpuPct = cpuPct;
        b.rssMb = static_cast<double>(rssPages) * static_cast<double>(pageBytes) / (1024.0 * 1024.0);
        b.state = state;
        all.append(b);
    }

    m_prevProcTicks = std::move(nextTicks);

    std::sort(all.begin(), all.end(), [](const ProcessBrief &a, const ProcessBrief &b) {
        if (a.cpuPct != b.cpuPct)
            return a.cpuPct > b.cpuPct;
        return a.rssMb > b.rssMb;
    });

    QSet<qint64> seen;
    for (int i = 0; i < all.size() && out.topProcesses.size() < 5; ++i) {
        out.topProcesses.append(all[i]);
        seen.insert(all[i].pid);
    }

    std::sort(all.begin(), all.end(), [](const ProcessBrief &a, const ProcessBrief &b) {
        return a.rssMb > b.rssMb;
    });
    for (int i = 0; i < all.size() && out.topProcesses.size() < 7; ++i) {
        if (!seen.contains(all[i].pid)) {
            out.topProcesses.append(all[i]);
            seen.insert(all[i].pid);
        }
    }
}

TelemetrySample TelemetryCollector::sample() {
    QElapsedTimer timer;
    timer.start();

    ensureStaticTopology();

    TelemetrySample out;
    out.timestampMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 monoMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now().time_since_epoch())
                              .count();
    out.monotonicMs = monoMs;
    const double dtSec = m_hasPrevSample ? qMax(0.05, static_cast<double>(monoMs - m_prevMonotonicMs) / 1000.0) : 0.0;

    m_lastTotalCpuDelta = 0;
    collectCpu(out, dtSec);
    collectMemory(out);
    collectPsi(out);
    collectDisk(out, dtSec);
    collectNetwork(out, dtSec);
    collectGpu(out, dtSec);
    collectPowerAndThermals(out, dtSec);
    collectSelfOverhead(out, dtSec);
    collectTopProcesses(out, m_lastTotalCpuDelta);

    m_prevMonotonicMs = monoMs;
    m_hasPrevSample = true;

    out.collectMs = static_cast<double>(timer.nsecsElapsed()) / 1000000.0;
    return out;
}
