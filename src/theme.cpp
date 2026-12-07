// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cmath>

namespace {

// Without Omarchy: a dark surface and Omarchy's fallback yellow.
const QHash<QString, QColor> &fallbackColors() {
    static const QHash<QString, QColor> colors{
        {"accent", QColor("#FFD60A")},  {"background", QColor("#0e0e10")}, {"foreground", QColor("#e6e6e9")},
        {"selection", QColor("#3a3a40")}, {"muted", QColor("#5c5c66")},    {"red", QColor("#f7768e")},
        {"green", QColor("#9ece6a")},   {"yellow", QColor("#e0af68")},     {"orange", QColor("#ff9e64")},
        {"blue", QColor("#7aa2f7")},    {"magenta", QColor("#bb9af7")},    {"cyan", QColor("#7dcfff")},
    };
    return colors;
}

struct ThemePreset {
    QString id;
    QString name;
    QString category;
    bool light;
    QHash<QString, QColor> colors;
};

const QList<ThemePreset> &themePresets() {
    static const QList<ThemePreset> presets = {
        {"omarchy-live", "Omarchy Live", "System", false, {}},
        {"8bit-cartridge", "8-Bit Cartridge", "Classic Console", false, {
            {"accent", QColor("#E42525")},
            {"background", QColor("#141418")},
            {"lighter_background", QColor("#1D1E24")},
            {"dark_background", QColor("#0D0D10")},
            {"foreground", QColor("#E4E6EE")},
            {"dark_foreground", QColor("#9297A8")},
            {"selection", QColor("#2D2F3A")},
            {"muted", QColor("#676C7E")},
            {"red", QColor("#F04444")},
            {"green", QColor("#58D854")},
            {"yellow", QColor("#F8B800")},
            {"orange", QColor("#FF7A2F")},
            {"blue", QColor("#3CBCFC")},
            {"magenta", QColor("#E858C8")},
            {"cyan", QColor("#3CBCFC")},
        }},
        {"16bit-mode7", "16-Bit Mode 7", "Classic Console", false, {
            {"accent", QColor("#9575ED")},
            {"background", QColor("#1B1826")},
            {"lighter_background", QColor("#252136")},
            {"dark_background", QColor("#13111C")},
            {"foreground", QColor("#ECE9F7")},
            {"dark_foreground", QColor("#9B93B8")},
            {"selection", QColor("#352E4D")},
            {"muted", QColor("#746B94")},
            {"red", QColor("#F05D6C")},
            {"green", QColor("#4AD6A8")},
            {"yellow", QColor("#F2C94C")},
            {"orange", QColor("#F2994A")},
            {"blue", QColor("#6C9DF7")},
            {"magenta", QColor("#C694F7")},
            {"cyan", QColor("#56CCF2")},
        }},
        {"pocket-matrix", "Pocket Matrix", "Classic Console", true, {
            {"accent", QColor("#1F4A1F")},
            {"background", QColor("#9AA866")},
            {"lighter_background", QColor("#A6B572")},
            {"dark_background", QColor("#879654")},
            {"foreground", QColor("#0F380F")},
            {"dark_foreground", QColor("#294D23")},
            {"selection", QColor("#7D8E4E")},
            {"muted", QColor("#395E2C")},
            {"red", QColor("#5E2118")},
            {"green", QColor("#1F4A1F")},
            {"yellow", QColor("#4B5313")},
            {"orange", QColor("#693714")},
            {"blue", QColor("#1E463A")},
            {"magenta", QColor("#3E324A")},
            {"cyan", QColor("#214D3A")},
        }},
        {"64bit-expansion", "64-Bit Expansion", "Classic Console", false, {
            {"accent", QColor("#2E6BFF")},
            {"background", QColor("#111521")},
            {"lighter_background", QColor("#191F30")},
            {"dark_background", QColor("#0B0E17")},
            {"foreground", QColor("#EDF2FF")},
            {"dark_foreground", QColor("#8D99B8")},
            {"selection", QColor("#27324D")},
            {"muted", QColor("#637091")},
            {"red", QColor("#E63946")},
            {"green", QColor("#2ECC71")},
            {"yellow", QColor("#F4B400")},
            {"orange", QColor("#FF8C42")},
            {"blue", QColor("#2E6BFF")},
            {"magenta", QColor("#A855F7")},
            {"cyan", QColor("#38BDF8")},
        }},
        {"blast-16", "Blast 16", "Classic Console", false, {
            {"accent", QColor("#1D6CF2")},
            {"background", QColor("#0D0F14")},
            {"lighter_background", QColor("#161A24")},
            {"dark_background", QColor("#07080B")},
            {"foreground", QColor("#F0F2FA")},
            {"dark_foreground", QColor("#8B95B0")},
            {"selection", QColor("#232B3D")},
            {"muted", QColor("#5E6882")},
            {"red", QColor("#FF3B4E")},
            {"green", QColor("#00D68F")},
            {"yellow", QColor("#FFB800")},
            {"orange", QColor("#FF7A00")},
            {"blue", QColor("#1D6CF2")},
            {"magenta", QColor("#C061FF")},
            {"cyan", QColor("#00C2FF")},
        }},
        {"turbo-dash", "Turbo Dash", "80s Retro Tech", false, {
            {"accent", QColor("#FF2E2E")},
            {"background", QColor("#090B0E")},
            {"lighter_background", QColor("#13171D")},
            {"dark_background", QColor("#050608")},
            {"foreground", QColor("#FFE4B8")},
            {"dark_foreground", QColor("#A68D68")},
            {"selection", QColor("#2A2022")},
            {"muted", QColor("#73634D")},
            {"red", QColor("#FF2E2E")},
            {"green", QColor("#2EE66B")},
            {"yellow", QColor("#FF9E00")},
            {"orange", QColor("#FF6B00")},
            {"blue", QColor("#38BDF8")},
            {"magenta", QColor("#FF4D8D")},
            {"cyan", QColor("#22D3EE")},
        }},
        {"miami-tape", "Miami Tape", "80s Retro Tech", false, {
            {"accent", QColor("#FF2E93")},
            {"background", QColor("#140B22")},
            {"lighter_background", QColor("#1F1233")},
            {"dark_background", QColor("#0D0717")},
            {"foreground", QColor("#F5ECFF")},
            {"dark_foreground", QColor("#A78CC7")},
            {"selection", QColor("#351D52")},
            {"muted", QColor("#7A6199")},
            {"red", QColor("#FF476F")},
            {"green", QColor("#3EFFA8")},
            {"yellow", QColor("#FFE600")},
            {"orange", QColor("#FF8533")},
            {"blue", QColor("#00B4FF")},
            {"magenta", QColor("#FF2E93")},
            {"cyan", QColor("#00F0FF")},
        }},
        {"crt-broadcast", "CRT Broadcast", "80s Retro Tech", false, {
            {"accent", QColor("#FF9F1C")},
            {"background", QColor("#111615")},
            {"lighter_background", QColor("#1A2220")},
            {"dark_background", QColor("#0B0E0D")},
            {"foreground", QColor("#D6EBE3")},
            {"dark_foreground", QColor("#819C92")},
            {"selection", QColor("#25332F")},
            {"muted", QColor("#5F786F")},
            {"red", QColor("#FF5964")},
            {"green", QColor("#52D17C")},
            {"yellow", QColor("#FFBF47")},
            {"orange", QColor("#FF9F1C")},
            {"blue", QColor("#4FA3E3")},
            {"magenta", QColor("#D48CF8")},
            {"cyan", QColor("#2EC4B6")},
        }},
    };
    return presets;
}

const ThemePreset *findPreset(const QString &id) {
    for (const auto &p : themePresets()) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

// Older and hand-made themes name some colors differently. Each key takes the
// first of its other names the theme has, in the order omarchy-theme-color
// (Omarchy's full resolver) tries them.
const QList<QStringList> &aliases() {
    static const QList<QStringList> aliases{
        {"background", "bg", "color0"}, {"foreground", "fg", "color7"}, {"red", "color1"},
        {"green", "color2"}, {"yellow", "color3"}, {"blue", "color4"}, {"magenta", "color5", "purple"},
        {"cyan", "color6"}, {"muted", "color8", "dark_foreground"},
        {"selection", "selection_background", "color8", "background"}, {"orange", "yellow"},
    };
    return aliases;
}

double luminance(const QColor &c) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

} // namespace

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprlandEvents)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory),
      m_shellConfigPath(directory.isEmpty() ? QDir::homePath() + "/.config/omarchy/shell.toml" : QString()) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners follow Hyprland's effective rounding, which themes and personal
    // overrides can both set, so ask hyprctl rather than reading its config.
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    const bool hyprland = directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl : hyprland ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code == 0 && status == QProcess::NormalExit && value.isDouble() && value.toInt(-1) >= 0
            && value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
        if (m_roundingAgain) {
            m_roundingAgain = false;
            refreshRounding();
        }
    });

    // Hyprland announces a reload on its event socket once the new values are
    // in effect (a theme switch, the user's own config), so ask again then
    // rather than polling.
    const QString events = !hyprlandEvents.isEmpty() ? hyprlandEvents
                         : hyprland ? qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/"
                                          + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock"
                                    : QString();
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine())
            if (m_events.readLine().startsWith("configreloaded>>"))
                refreshRounding();
    });
    // Asked again on every connection, since a reload may have come between.
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        m_reconnect.setInterval(1000);
        refreshRounding();
    });
    // A socket that can't be reached or drops is tried again, less often each time.
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_reconnect, &QTimer::timeout, this, [this, events] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        m_events.abort();
        m_events.connectToServer(events, QIODevice::ReadOnly);
    });
    if (!events.isEmpty())
        m_events.connectToServer(events, QIODevice::ReadOnly);
    refreshRounding();
    reload();
}

Theme::~Theme() {
    // Nothing reconnects or asks again while the members go.
    m_events.disconnect();
    m_roundingProcess.disconnect();
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty())
        return;
    // A query still running may have read the value from before the reload.
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingAgain = true;
        return;
    }
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

// Every `key = "#rrggbb"` in a colors.toml, quoted or bare, with or without a
// trailing comment, and whether the theme is light: its `mode`, a light.mode
// file beside it, or failing both a light background, as Omarchy decides it.
Theme::Palette Theme::readThemeColors(const QString &path) {
    Palette palette;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return palette;
    static const QRegularExpression entry(R"re(^\s*([a-z0-9_]+)\s*=\s*(["']?)(#[0-9a-fA-F]{6}|light|dark)\2\s*(#.*)?$)re");
    QHash<QString, QString> modes;
    while (!file.atEnd()) {
        const auto match = entry.match(QString::fromUtf8(file.readLine()).trimmed());
        if (!match.hasMatch())
            continue;
        const QString key = match.captured(1), value = match.captured(3);
        if (value.startsWith('#'))
            palette.colors.insert(key, QColor(value));
        else
            modes.insert(key, value);
    }
    for (const QStringList &names : aliases())
        for (const QString &name : names.mid(1))
            if (!palette.colors.contains(names.first()) && palette.colors.contains(name))
                palette.colors.insert(names.first(), palette.colors.value(name));

    QString mode = modes.value("mode", modes.value("theme_type"));
    if (mode.isEmpty() && QFileInfo::exists(QFileInfo(path).absolutePath() + "/light.mode"))
        mode = "light";
    if (mode.isEmpty() && palette.colors.contains("background")) {
        const QColor background = palette.colors.value("background");
        mode = background.red() + background.green() + background.blue() > 382 ? "light" : "dark";
    }
    palette.light = mode == "light";
    return palette;
}

QColor Theme::color(const QString &key) const {
    if (m_themeId != "omarchy-live") {
        if (const ThemePreset *preset = findPreset(m_themeId)) {
            if (const auto it = preset->colors.constFind(key); it != preset->colors.constEnd())
                return *it;
        }
    }
    if (const auto it = m_colors.constFind(key); it != m_colors.constEnd())
        return *it;
    return fallbackColors().value(key, fallbackColors().value("foreground"));
}

QVariantMap Theme::colors() const {
    QVariantMap colors;
    for (auto it = fallbackColors().begin(); it != fallbackColors().end(); ++it)
        colors.insert(it.key(), it.value());
    for (auto it = m_colors.begin(); it != m_colors.end(); ++it)
        colors.insert(it.key(), it.value());
    if (m_themeId != "omarchy-live") {
        if (const ThemePreset *preset = findPreset(m_themeId)) {
            for (auto it = preset->colors.begin(); it != preset->colors.end(); ++it)
                colors.insert(it.key(), it.value());
        }
    }
    return colors;
}

bool Theme::light() const {
    if (m_themeId != "omarchy-live") {
        if (const ThemePreset *preset = findPreset(m_themeId))
            return preset->light;
    }
    return m_light;
}

QColor Theme::cardBackground() const {
    const QColor explicitCard = color("lighter_background");
    if (colors().contains("lighter_background"))
        return explicitCard;
    return light() ? background().darker(104) : background().lighter(128);
}

QColor Theme::bezelBorder() const {
    if (m_themeId != "omarchy-live")
        return accent().darker(light() ? 110 : 165);
    return color("selection");
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QColor Theme::accentForeground() const {
    return luminance(accent()) > .179 ? QColor("black") : QColor("white");
}

void Theme::setThemeId(const QString &id) {
    const QString resolved = findPreset(id) ? id : "omarchy-live";
    if (m_themeId == resolved)
        return;
    m_themeId = resolved;
    emit changed();
}

QString Theme::themeName() const {
    if (const ThemePreset *preset = findPreset(m_themeId))
        return preset->name;
    return "Omarchy Live";
}

QVariantList Theme::availableThemes() const {
    QVariantList list;
    for (const auto &p : themePresets()) {
        list.append(QVariantMap{
            {"id", p.id},
            {"name", p.name},
            {"category", p.category},
        });
    }
    return list;
}

void Theme::cycleTheme() {
    const auto &presets = themePresets();
    int idx = 0;
    for (int i = 0; i < presets.size(); ++i) {
        if (presets[i].id == m_themeId) {
            idx = (i + 1) % presets.size();
            break;
        }
    }
    setThemeId(presets[idx].id);
}

void Theme::setMeterStyle(const QString &style) {
    const QString normalized = (style == "segmented") ? "segmented" : "smooth";
    if (m_meterStyle == normalized)
        return;
    m_meterStyle = normalized;
    emit meterStyleChanged();
}

void Theme::toggleMeterStyle() {
    setMeterStyle(m_meterStyle == "segmented" ? "smooth" : "segmented");
}

void Theme::reloadTextSize() {
    if (m_shellConfigPath.isEmpty())
        return;
    int nextSize = 12;
    const QStringList candidates{m_shellConfigPath, m_directory + "/theme/shell.toml"};
    static const QRegularExpression baseSizeRe(R"(^\s*base-size\s*=\s*(\d+))");
    for (const QString &path : candidates) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        while (!file.atEnd()) {
            const auto match = baseSizeRe.match(QString::fromUtf8(file.readLine()));
            if (match.hasMatch()) {
                nextSize = qBound(10, match.captured(1).toInt(), 20);
                m_textSize = nextSize;
                return;
            }
        }
    }
    m_textSize = nextSize;
}

void Theme::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without a restart.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml"};
    if (!m_shellConfigPath.isEmpty() && QFileInfo::exists(m_shellConfigPath))
        candidates << m_shellConfigPath;
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const int oldSize = m_textSize;
    reloadTextSize();
    const Palette palette = readThemeColors(m_directory + "/theme/colors.toml");
    const bool light = palette.colors.isEmpty() ? false : palette.light;
    if (palette.colors != m_colors || light != m_light || oldSize != m_textSize) {
        m_colors = palette.colors;
        m_light = light;
        emit changed();
    }
}
