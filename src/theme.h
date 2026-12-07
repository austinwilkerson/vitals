#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

// Follows the Omarchy theme live (its whole palette, light/dark, and
// Hyprland's window rounding) and adds opt-in retro console & 80s presets
// plus Smooth vs. Segmented LED meter rendering style.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor cardBackground READ cardBackground NOTIFY changed)
    Q_PROPERTY(QColor bezelBorder READ bezelBorder NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(int textSize READ textSize NOTIFY changed)
    Q_PROPERTY(QString themeId READ themeId WRITE setThemeId NOTIFY changed)
    Q_PROPERTY(QString themeName READ themeName NOTIFY changed)
    Q_PROPERTY(bool isRetroPreset READ isRetroPreset NOTIFY changed)
    Q_PROPERTY(QVariantList availableThemes READ availableThemes CONSTANT)
    Q_PROPERTY(QString meterStyle READ meterStyle WRITE setMeterStyle NOTIFY meterStyleChanged)
    Q_PROPERTY(bool segmentedMeters READ segmentedMeters NOTIFY meterStyleChanged)

public:
    // Tests pass a temp directory, a fake hyprctl, and their own event socket.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QColor cardBackground() const;
    QColor bezelBorder() const;
    QVariantMap colors() const;
    bool light() const;
    int radius() const { return m_radius; }
    int textSize() const { return m_textSize; }

    QString themeId() const { return m_themeId; }
    void setThemeId(const QString &id);
    QString themeName() const;
    bool isRetroPreset() const { return m_themeId != "omarchy-live"; }
    QVariantList availableThemes() const;
    Q_INVOKABLE void cycleTheme();

    QString meterStyle() const { return m_meterStyle; }
    void setMeterStyle(const QString &style);
    bool segmentedMeters() const { return m_meterStyle == "segmented"; }
    Q_INVOKABLE void toggleMeterStyle();

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);

signals:
    void changed();
    void meterStyleChanged();

private:
    QColor color(const QString &key) const;
    void reload();
    void refreshRounding();
    void reloadTextSize();

    QString m_directory;
    QString m_shellConfigPath;
    QHash<QString, QColor> m_colors;
    bool m_light = false;
    int m_textSize = 12;
    QString m_themeId = "omarchy-live";
    QString m_meterStyle = "smooth";
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
