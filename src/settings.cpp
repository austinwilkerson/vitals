#include "settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <grp.h>
#include <unistd.h>

namespace {

constexpr const char *kBindBegin = "-- vitals --bind: begin.";
constexpr const char *kBindEnd = "-- vitals --bind: end.";

bool writeAtomicFile(const QString &path, const QByteArray &data, QString *errOut = nullptr) {
    QFileInfo fi(path);
    if (!fi.absoluteDir().exists() && !QDir().mkpath(fi.absolutePath())) {
        if (errOut)
            *errOut = QString("Cannot create directory %1").arg(fi.absolutePath());
        return false;
    }
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) {
        if (errOut)
            *errOut = f.errorString();
        return false;
    }
    if (f.write(data) != data.size() || !f.commit()) {
        if (errOut)
            *errOut = f.errorString();
        return false;
    }
    return true;
}

QString shellSingleQuote(const QString &s) {
    QString out = s;
    out.replace('\'', "'\\''");
    return "'" + out + "'";
}

} // namespace

Settings::Settings(SettingsPaths paths, QObject *parent)
    : QObject(parent),
      m_paths(std::move(paths)) {
    const QString home = QDir::homePath();
    if (m_paths.configFile.isEmpty())
        m_paths.configFile = home + "/.config/vitals/settings.json";
    if (m_paths.systemdUserDir.isEmpty())
        m_paths.systemdUserDir = home + "/.config/systemd/user";
    if (m_paths.bindingsLuaFile.isEmpty())
        m_paths.bindingsLuaFile = home + "/.config/hypr/bindings.lua";
    if (m_paths.systemctlBin.isEmpty())
        m_paths.systemctlBin = QStandardPaths::findExecutable("systemctl");
    if (m_paths.pkexecBin.isEmpty())
        m_paths.pkexecBin = QStandardPaths::findExecutable("pkexec");
    if (m_paths.hyprctlBin.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        m_paths.hyprctlBin = QStandardPaths::findExecutable("hyprctl");
    if (m_paths.executablePath.isEmpty())
        m_paths.executablePath = QCoreApplication::applicationFilePath();

    loadPreferences();
    refreshDaemonStatus();
    refreshSensorPermissions();
    refreshBindingsState();
}

Settings::~Settings() {
    for (QProcess *p : {&m_systemctlProc, &m_pkexecProc, &m_hyprctlProc}) {
        p->disconnect();
        if (p->state() != QProcess::NotRunning) {
            p->kill();
            p->waitForFinished(500);
        }
    }
}

void Settings::loadPreferences() {
    QFile f(m_paths.configFile);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    if (obj.contains("themeId"))
        m_themeId = obj.value("themeId").toString("omarchy-live");
    if (obj.contains("meterStyle")) {
        const QString style = obj.value("meterStyle").toString("smooth");
        m_meterStyle = (style == "segmented") ? "segmented" : "smooth";
    }
    if (obj.contains("selfMonitorEnabled"))
        m_selfMonitorEnabled = obj.value("selfMonitorEnabled").toBool(true);
    if (obj.contains("retentionMinutes")) {
        const int m = obj.value("retentionMinutes").toInt(30);
        m_retentionMinutes = (m == 60 || m == 120) ? m : 30;
    }
}

void Settings::savePreferences() {
    QJsonObject obj;
    obj.insert("themeId", m_themeId);
    obj.insert("meterStyle", m_meterStyle);
    obj.insert("selfMonitorEnabled", m_selfMonitorEnabled);
    obj.insert("retentionMinutes", m_retentionMinutes);
    writeAtomicFile(m_paths.configFile, QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

void Settings::setThemeId(const QString &id) {
    if (m_themeId == id)
        return;
    m_themeId = id;
    savePreferences();
    emit preferencesChanged();
}

void Settings::setMeterStyle(const QString &style) {
    const QString norm = (style == "segmented") ? "segmented" : "smooth";
    if (m_meterStyle == norm)
        return;
    m_meterStyle = norm;
    savePreferences();
    emit preferencesChanged();
}

void Settings::setSelfMonitorEnabled(bool enabled) {
    if (m_selfMonitorEnabled == enabled)
        return;
    m_selfMonitorEnabled = enabled;
    savePreferences();
    emit preferencesChanged();
}

void Settings::setRetentionMinutes(int minutes) {
    const int norm = (minutes == 60 || minutes == 120) ? minutes : 30;
    if (m_retentionMinutes == norm)
        return;
    m_retentionMinutes = norm;
    savePreferences();
    emit preferencesChanged();
}

void Settings::refreshDaemonStatus() {
    const QString unitPath = m_paths.systemdUserDir + "/vitalsd.service";
    const QString wantPath = m_paths.systemdUserDir + "/default.target.wants/vitalsd.service";
    m_daemonServiceEnabled = QFileInfo::exists(unitPath) && QFileInfo::exists(wantPath);
    if (m_daemonMessage.isEmpty()) {
        m_daemonMessage = m_daemonServiceEnabled
                              ? tr("vitalsd.service enabled for background recording")
                              : tr("Background service disabled (in-app recorder active)");
    }
    emit daemonChanged();
}

void Settings::setDaemonServiceEnabled(bool enabled) {
    if (m_daemonBusy)
        return;

    const QString unitPath = m_paths.systemdUserDir + "/vitalsd.service";
    const QString exe = m_paths.executablePath.isEmpty() ? "vitals" : m_paths.executablePath;

    if (enabled) {
        const QString unitBody = QString(
            "[Unit]\n"
            "Description=Vitals Always-On Performance Black Box Daemon\n"
            "After=graphical-session-pre.target\n\n"
            "[Service]\n"
            "Type=simple\n"
            "ExecStart=%1 --daemon\n"
            "Restart=on-failure\n"
            "RestartSec=2\n\n"
            "[Install]\n"
            "WantedBy=default.target\n")
                                     .arg(exe);
        QString err;
        if (!writeAtomicFile(unitPath, unitBody.toUtf8(), &err)) {
            m_daemonMessage = err;
            emit daemonChanged();
            return;
        }
    }

    if (m_paths.systemctlBin.isEmpty()) {
        if (!enabled)
            QFile::remove(unitPath);
        m_daemonServiceEnabled = enabled;
        m_daemonMessage = enabled ? tr("Service unit written (systemctl not found)")
                                  : tr("Service unit removed");
        emit daemonChanged();
        return;
    }

    m_daemonBusy = true;
    m_daemonMessage = enabled ? tr("Enabling vitalsd.service...") : tr("Disabling vitalsd.service...");
    emit daemonChanged();

    m_systemctlProc.disconnect();
    connect(&m_systemctlProc, &QProcess::finished, this, [this, enabled, unitPath](int code, QProcess::ExitStatus st) {
        m_daemonBusy = false;
        if (code == 0 && st == QProcess::NormalExit) {
            if (!enabled)
                QFile::remove(unitPath);
            m_daemonServiceEnabled = enabled;
            m_daemonMessage = enabled ? tr("vitalsd.service is active") : tr("vitalsd.service disabled");
        } else {
            const QString err = QString::fromUtf8(m_systemctlProc.readAllStandardError()).trimmed();
            m_daemonMessage = err.isEmpty() ? tr("systemctl exited with an error") : err;
        }
        emit daemonChanged();
    });
    connect(&m_systemctlProc, &QProcess::errorOccurred, this, [this] {
        m_daemonBusy = false;
        m_daemonMessage = tr("Failed to run systemctl");
        emit daemonChanged();
    });

    const QString cmd = enabled
                            ? "systemctl --user daemon-reload && systemctl --user enable --now vitalsd.service"
                            : "systemctl --user disable --now vitalsd.service && systemctl --user daemon-reload";
    // Substitute injected systemctl binary cleanly when tests provide a mock.
    QString finalCmd = cmd;
    if (m_paths.systemctlBin != "systemctl")
        finalCmd.replace("systemctl", shellSingleQuote(m_paths.systemctlBin));
    m_systemctlProc.start("/bin/sh", {"-c", finalCmd});
}

QString Settings::resolveGroupName() {
    // Prefer wheel if the user belongs to it; otherwise fall back to primary group.
    if (struct group *grp = ::getgrnam("wheel")) {
        const gid_t wheelGid = grp->gr_gid;
        if (::getgid() == wheelGid)
            return "wheel";
        int ngroups = 64;
        QList<gid_t> gids(ngroups);
        if (::getgrouplist(::getlogin() ? ::getlogin() : "", ::getgid(), gids.data(), &ngroups) >= 0) {
            for (int i = 0; i < ngroups; ++i) {
                if (gids[i] == wheelGid)
                    return "wheel";
            }
        }
    }
    if (struct group *prim = ::getgrgid(::getgid()))
        return QString::fromUtf8(prim->gr_name);
    return "wheel";
}

void Settings::refreshSensorPermissions() {
    auto checkReadable = [](const QString &path) {
        if (!QFileInfo::exists(path))
            return false;
        QFile f(path);
        return f.open(QIODevice::ReadOnly);
    };
    m_raplReadable = checkReadable(m_paths.raplEnergyFile);
    m_dmiReadable = checkReadable(m_paths.dmiTableFile);
    const bool raplExists = QFileInfo::exists(m_paths.raplEnergyFile);
    const bool dmiExists = QFileInfo::exists(m_paths.dmiTableFile);
    const bool rulesInstalled = QFileInfo::exists(m_paths.udevRuleFile) && QFileInfo::exists(m_paths.tmpfilesRuleFile);
    const bool targetsReadable = (!raplExists || m_raplReadable) && (!dmiExists || m_dmiReadable)
                                 && (raplExists || dmiExists);
    m_sensorAccessEnabled = rulesInstalled && (targetsReadable || (!raplExists && !dmiExists));
    if (m_sensorAccessMessage.isEmpty()) {
        if (m_raplReadable && m_dmiReadable)
            m_sensorAccessMessage = tr("RAPL CPU watts and SMBIOS RAM specs are readable");
        else
            m_sensorAccessMessage = tr("Optional: grant narrow group-read access for RAPL CPU watts and SMBIOS RAM specs");
    }
    emit sensorAccessChanged();
}

void Settings::enableSensorAccess() {
    if (m_sensorAccessBusy)
        return;
    if (m_paths.pkexecBin.isEmpty()) {
        m_sensorAccessMessage = tr("pkexec is not installed on this system");
        emit sensorAccessChanged();
        return;
    }

    const QString group = resolveGroupName();
    const QString tmpfilesContent = QString(
        "z /sys/class/powercap/intel-rapl:*/energy_uj 0440 root %1 -\n"
        "z /sys/class/powercap/intel-rapl:*/*/energy_uj 0440 root %1 -\n"
        "z /sys/devices/virtual/powercap/intel-rapl/intel-rapl:*/energy_uj 0440 root %1 -\n"
        "z /sys/devices/virtual/powercap/intel-rapl/intel-rapl:*/*/energy_uj 0440 root %1 -\n"
        "z /sys/firmware/dmi/tables/DMI 0440 root %1 -\n"
        "z /sys/firmware/dmi/tables/smbios_entry_point 0440 root %1 -\n")
                                        .arg(group);

    const QString udevContent = QString(
        "SUBSYSTEM==\"powercap\", KERNEL==\"intel-rapl:*\", RUN+=\"/bin/chgrp %1 %S%p/energy_uj\", RUN+=\"/bin/chmod 0440 %S%p/energy_uj\"\n")
                                    .arg(group);

    const QString script = QString(
        "set -e\n"
        "mkdir -p \"$(dirname %1)\" \"$(dirname %2)\"\n"
        "printf '%s' %3 > %1\n"
        "printf '%s' %4 > %2\n"
        "chmod 0644 %1 %2\n"
        "systemd-tmpfiles --create %2 >/dev/null 2>&1 || true\n"
        "for p in /sys/class/powercap/intel-rapl:*/energy_uj /sys/class/powercap/intel-rapl:*/*/energy_uj /sys/firmware/dmi/tables/DMI /sys/firmware/dmi/tables/smbios_entry_point; do\n"
        "  [ -e \"$p\" ] && chgrp %5 \"$p\" && chmod 0440 \"$p\" || true\n"
        "done\n"
        "udevadm control --reload >/dev/null 2>&1 || true\n")
                               .arg(shellSingleQuote(m_paths.udevRuleFile),
                                    shellSingleQuote(m_paths.tmpfilesRuleFile),
                                    shellSingleQuote(udevContent),
                                    shellSingleQuote(tmpfilesContent),
                                    shellSingleQuote(group));

    m_sensorAccessBusy = true;
    m_sensorAccessMessage = tr("Waiting for polkit authorization...");
    emit sensorAccessChanged();

    m_pkexecProc.disconnect();
    connect(&m_pkexecProc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st) {
        m_sensorAccessBusy = false;
        if (code == 0 && st == QProcess::NormalExit) {
            m_sensorAccessMessage = tr("Sensor access rules installed");
            refreshSensorPermissions();
        } else if (code == 126 || code == 127) {
            m_sensorAccessMessage = tr("Authorization cancelled");
            emit sensorAccessChanged();
        } else {
            const QString err = QString::fromUtf8(m_pkexecProc.readAllStandardError()).trimmed();
            m_sensorAccessMessage = err.isEmpty() ? tr("Failed to install sensor access rules") : err;
            emit sensorAccessChanged();
        }
    });
    connect(&m_pkexecProc, &QProcess::errorOccurred, this, [this] {
        m_sensorAccessBusy = false;
        m_sensorAccessMessage = tr("Failed to launch pkexec");
        emit sensorAccessChanged();
    });
    m_pkexecProc.start(m_paths.pkexecBin, {"/bin/sh", "-c", script});
}

void Settings::revokeSensorAccess() {
    if (m_sensorAccessBusy)
        return;
    if (m_paths.pkexecBin.isEmpty()) {
        m_sensorAccessMessage = tr("pkexec is not installed on this system");
        emit sensorAccessChanged();
        return;
    }

    const QString script = QString(
        "set -e\n"
        "rm -f %1 %2\n"
        "for p in /sys/class/powercap/intel-rapl:*/energy_uj /sys/class/powercap/intel-rapl:*/*/energy_uj /sys/firmware/dmi/tables/DMI /sys/firmware/dmi/tables/smbios_entry_point; do\n"
        "  [ -e \"$p\" ] && chown root:root \"$p\" && chmod 0400 \"$p\" || true\n"
        "done\n"
        "udevadm control --reload >/dev/null 2>&1 || true\n")
                               .arg(shellSingleQuote(m_paths.udevRuleFile),
                                    shellSingleQuote(m_paths.tmpfilesRuleFile));

    m_sensorAccessBusy = true;
    m_sensorAccessMessage = tr("Waiting for polkit authorization...");
    emit sensorAccessChanged();

    m_pkexecProc.disconnect();
    connect(&m_pkexecProc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st) {
        m_sensorAccessBusy = false;
        if (code == 0 && st == QProcess::NormalExit) {
            m_sensorAccessMessage = tr("Sensor access rules removed");
            refreshSensorPermissions();
        } else if (code == 126 || code == 127) {
            m_sensorAccessMessage = tr("Authorization cancelled");
            emit sensorAccessChanged();
        } else {
            const QString err = QString::fromUtf8(m_pkexecProc.readAllStandardError()).trimmed();
            m_sensorAccessMessage = err.isEmpty() ? tr("Failed to revoke sensor access rules") : err;
            emit sensorAccessChanged();
        }
    });
    connect(&m_pkexecProc, &QProcess::errorOccurred, this, [this] {
        m_sensorAccessBusy = false;
        m_sensorAccessMessage = tr("Failed to launch pkexec");
        emit sensorAccessChanged();
    });
    m_pkexecProc.start(m_paths.pkexecBin, {"/bin/sh", "-c", script});
}

void Settings::refreshBindingsState() {
    QFile f(m_paths.bindingsLuaFile);
    if (!f.open(QIODevice::ReadOnly)) {
        m_superShiftTBound = false;
        emit bindingsChanged();
        return;
    }
    const QString content = QString::fromUtf8(f.readAll());
    m_superShiftTBound = content.contains(kBindBegin) && content.contains(kBindEnd);
    emit bindingsChanged();
}

void Settings::setSuperShiftTBound(bool enabled) {
    QString existing;
    const bool hadFile = QFileInfo::exists(m_paths.bindingsLuaFile);
    if (hadFile) {
        QFile f(m_paths.bindingsLuaFile);
        if (!f.open(QIODevice::ReadOnly)) {
            m_bindingsMessage = f.errorString();
            emit bindingsChanged();
            return;
        }
        existing = QString::fromUtf8(f.readAll());
        // Create timestamped backup before modifying bindings.lua.
        const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        const QString backupPath = m_paths.bindingsLuaFile + ".bak-vitals-" + stamp;
        QString bErr;
        if (!writeAtomicFile(backupPath, existing.toUtf8(), &bErr)) {
            m_bindingsMessage = tr("Backup failed: %1").arg(bErr);
            emit bindingsChanged();
            return;
        }
    }

    // Strip any existing managed block first so toggling is idempotent.
    static const QRegularExpression blockRe(
        R"re(\n?-- vitals --bind: begin\.[\s\S]*?-- vitals --bind: end\.\n?)re");
    QString cleaned = existing;
    cleaned.remove(blockRe);
    cleaned = cleaned.trimmed();

    QString nextContent = cleaned;
    if (enabled) {
        const QString block = QString(
            "%1 Managed by Vitals Settings; toggling off removes this block cleanly.\n"
            "o.rebind(\"SUPER + SHIFT + T\", \"System Vitals\", { launch = \"vitals\", focus = \"^vitals$\" })\n"
            "%2\n")
                                  .arg(kBindBegin, kBindEnd);
        if (!nextContent.isEmpty())
            nextContent += "\n\n";
        nextContent += block;
    } else if (!nextContent.isEmpty()) {
        nextContent += "\n";
    }

    QString err;
    if (!writeAtomicFile(m_paths.bindingsLuaFile, nextContent.toUtf8(), &err)) {
        m_bindingsMessage = err;
        emit bindingsChanged();
        return;
    }

    m_superShiftTBound = enabled;
    m_bindingsMessage = enabled ? tr("Bound Super+Shift+T to Vitals (backup saved)")
                                : tr("Restored default Super+Shift+T (btop)");
    emit bindingsChanged();

    if (!m_paths.hyprctlBin.isEmpty()) {
        if (m_hyprctlProc.state() != QProcess::NotRunning) {
            m_hyprctlProc.kill();
            m_hyprctlProc.waitForFinished(200);
        }
        m_hyprctlProc.start(m_paths.hyprctlBin, {"reload"});
    }
}
