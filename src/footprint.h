#pragma once

#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>

struct TreemapNode {
    QString name;
    QString path;
    bool isDir = false;
    qint64 bytes = 0;
    double sharePct = 0.0;

    QVariantMap toMap() const;
};

struct TreemapResult {
    QString rootPath;
    qint64 totalBytes = 0;
    bool truncated = false;
    QList<TreemapNode> children;

    QVariantMap toMap() const;
};

struct StorageHealthEntry {
    QString device;
    QString model;
    QString firmware;
    QString kind; // NVMe | SSD | HDD | eMMC
    double sizeGib = 0.0;
    QString scheduler;
    double tempC = -1.0;
    QString smartState; // Measured | Unavailable | Restricted
    QString smartDetail;

    QVariantMap toMap() const;
};

struct PackageFootprintEntry {
    QString name;
    QString version;
    QString source; // pacman | flatpak
    double sizeMb = 0.0;
    QString description;

    QVariantMap toMap() const;
};

struct NetworkConnectionEntry {
    QString protocol;
    QString localAddress;
    int localPort = 0;
    QString remoteAddress;
    int remotePort = 0;
    QString state;
    qint64 pid = 0;
    QString processName;

    QVariantMap toMap() const;
};

// Pure-Linux Workspace 4 collectors (disk treemap, storage health, active
// network connections, and pacman/Flatpak package sizes) built to run off the
// GUI thread.
class FootprintCollector {
public:
    static TreemapResult scanDirectory(const QString &rootPath, const std::atomic<bool> *cancel = nullptr,
                                       int maxEntries = 120000);
    static QList<StorageHealthEntry> collectStorageHealth(const QString &sysRoot = "/sys");
    static QList<NetworkConnectionEntry> collectNetworkConnections(const QString &procRoot = "/proc");
    static QList<PackageFootprintEntry> collectPackages(const QString &pacmanLocalDir = "/var/lib/pacman/local");
};
