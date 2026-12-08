#pragma once

#include <QObject>
#include <QProcess>
#include <QString>

struct SettingsPaths {
    QString configFile;
    QString systemdUserDir;
    QString bindingsLuaFile;
    QString raplEnergyFile = "/sys/class/powercap/intel-rapl:0/energy_uj";
    QString dmiTableFile = "/sys/firmware/dmi/tables/DMI";
    QString udevRuleFile = "/etc/udev/rules.d/60-vitals-sensors.rules";
    QString tmpfilesRuleFile = "/etc/tmpfiles.d/vitals-sensors.conf";
    QString systemctlBin;
    QString pkexecBin;
    QString hyprctlBin;
    QString executablePath;
};

// Persists user preferences and manages strictly opt-in integrations:
// systemd --user vitalsd.service, polkit/udev sensor permissions, and
// optional Super+Shift+T Hyprland rebind with clean backup & restore.
class Settings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString themeId READ themeId WRITE setThemeId NOTIFY preferencesChanged)
    Q_PROPERTY(QString meterStyle READ meterStyle WRITE setMeterStyle NOTIFY preferencesChanged)
    Q_PROPERTY(bool selfMonitorEnabled READ selfMonitorEnabled WRITE setSelfMonitorEnabled NOTIFY preferencesChanged)
    Q_PROPERTY(int retentionMinutes READ retentionMinutes WRITE setRetentionMinutes NOTIFY preferencesChanged)

    Q_PROPERTY(bool daemonServiceEnabled READ daemonServiceEnabled NOTIFY daemonChanged)
    Q_PROPERTY(bool daemonBusy READ daemonBusy NOTIFY daemonChanged)
    Q_PROPERTY(QString daemonMessage READ daemonMessage NOTIFY daemonChanged)

    Q_PROPERTY(bool sensorAccessEnabled READ sensorAccessEnabled NOTIFY sensorAccessChanged)
    Q_PROPERTY(bool sensorAccessBusy READ sensorAccessBusy NOTIFY sensorAccessChanged)
    Q_PROPERTY(bool raplReadable READ raplReadable NOTIFY sensorAccessChanged)
    Q_PROPERTY(bool dmiReadable READ dmiReadable NOTIFY sensorAccessChanged)
    Q_PROPERTY(QString sensorAccessMessage READ sensorAccessMessage NOTIFY sensorAccessChanged)

    Q_PROPERTY(bool superShiftTBound READ superShiftTBound NOTIFY bindingsChanged)
    Q_PROPERTY(QString bindingsMessage READ bindingsMessage NOTIFY bindingsChanged)

public:
    explicit Settings(SettingsPaths paths = {}, QObject *parent = nullptr);
    ~Settings() override;

    QString themeId() const { return m_themeId; }
    void setThemeId(const QString &id);

    QString meterStyle() const { return m_meterStyle; }
    void setMeterStyle(const QString &style);

    bool selfMonitorEnabled() const { return m_selfMonitorEnabled; }
    void setSelfMonitorEnabled(bool enabled);

    int retentionMinutes() const { return m_retentionMinutes; }
    void setRetentionMinutes(int minutes);

    bool daemonServiceEnabled() const { return m_daemonServiceEnabled; }
    bool daemonBusy() const { return m_daemonBusy; }
    QString daemonMessage() const { return m_daemonMessage; }
    Q_INVOKABLE void setDaemonServiceEnabled(bool enabled);
    Q_INVOKABLE void refreshDaemonStatus();

    bool sensorAccessEnabled() const { return m_sensorAccessEnabled; }
    bool sensorAccessBusy() const { return m_sensorAccessBusy; }
    bool raplReadable() const { return m_raplReadable; }
    bool dmiReadable() const { return m_dmiReadable; }
    QString sensorAccessMessage() const { return m_sensorAccessMessage; }
    Q_INVOKABLE void enableSensorAccess();
    Q_INVOKABLE void revokeSensorAccess();
    Q_INVOKABLE void refreshSensorPermissions();

    bool superShiftTBound() const { return m_superShiftTBound; }
    QString bindingsMessage() const { return m_bindingsMessage; }
    Q_INVOKABLE void setSuperShiftTBound(bool enabled);
    Q_INVOKABLE void refreshBindingsState();

signals:
    void preferencesChanged();
    void daemonChanged();
    void sensorAccessChanged();
    void bindingsChanged();

private:
    void loadPreferences();
    void savePreferences();
    static QString resolveGroupName();

    SettingsPaths m_paths;
    QString m_themeId = "omarchy-live";
    QString m_meterStyle = "smooth";
    bool m_selfMonitorEnabled = true;
    int m_retentionMinutes = 30;

    bool m_daemonServiceEnabled = false;
    bool m_daemonBusy = false;
    QString m_daemonMessage;
    QProcess m_systemctlProc;

    bool m_sensorAccessEnabled = false;
    bool m_sensorAccessBusy = false;
    bool m_raplReadable = false;
    bool m_dmiReadable = false;
    QString m_sensorAccessMessage;
    QProcess m_pkexecProc;

    bool m_superShiftTBound = false;
    QString m_bindingsMessage;
    QProcess m_hyprctlProc;
};
