#include "portalfilepicker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QUrl>
#include <QWindow>

namespace {

constexpr const char *kPortalService = "org.freedesktop.portal.Desktop";
constexpr const char *kPortalPath = "/org/freedesktop/portal/desktop";
constexpr const char *kFileChooserIface = "org.freedesktop.portal.FileChooser";
constexpr const char *kRequestIface = "org.freedesktop.portal.Request";

// xdg-desktop-portal filter format: a(sa(us))
struct PortalFilterRule {
    uint type = 0; // 0 = glob pattern
    QString pattern;
};

struct PortalFilter {
    QString name;
    QList<PortalFilterRule> rules;
};

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterRule &rule) {
    arg.beginStructure();
    arg << rule.type << rule.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterRule &rule) {
    arg.beginStructure();
    arg >> rule.type >> rule.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &filter) {
    arg.beginStructure();
    arg << filter.name << filter.rules;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &filter) {
    arg.beginStructure();
    arg >> filter.name >> filter.rules;
    arg.endStructure();
    return arg;
}

void registerPortalTypes() {
    static bool registered = false;
    if (registered)
        return;
    registered = true;
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<QList<PortalFilterRule>>();
    qDBusRegisterMetaType<PortalFilter>();
    qDBusRegisterMetaType<QList<PortalFilter>>();
}

} // namespace

Q_DECLARE_METATYPE(PortalFilterRule)
Q_DECLARE_METATYPE(PortalFilter)

PortalFilePicker::PortalFilePicker(QObject *parent)
    : FilePicker(parent),
      m_portalWatcher(kPortalService, QDBusConnection::sessionBus(), QDBusServiceWatcher::WatchForOwnerChange) {
    registerPortalTypes();
    connect(&m_portalWatcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &newOwner) {
                if (newOwner.isEmpty() && m_activeCallback)
                    finishRequest({}, tr("Desktop file portal exited before completing the dialog"));
            });
}

PortalFilePicker::~PortalFilePicker() {
    if (!m_activeRequestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(kPortalService, m_activeRequestPath, kRequestIface,
                                                 "Response", this, SLOT(onPortalResponse(uint, QVariantMap)));
    }
}

void PortalFilePicker::openFile(QWindow *parentWindow, const QString &title, const QString &filterLabel,
                                const QStringList &patterns, Callback done) {
    invokeChooser(false, parentWindow, title, {}, filterLabel, patterns, std::move(done));
}

void PortalFilePicker::saveFile(QWindow *parentWindow, const QString &title, const QString &suggestedName,
                                const QString &filterLabel, const QStringList &patterns, Callback done) {
    invokeChooser(true, parentWindow, title, suggestedName, filterLabel, patterns, std::move(done));
}

QString PortalFilePicker::nextToken() {
    return QString("vitals_%1").arg(++m_tokenCounter);
}

void PortalFilePicker::invokeChooser(bool isSave, QWindow *parentWindow, const QString &title,
                                     const QString &suggestedName, const QString &filterLabel,
                                     const QStringList &patterns, Callback done) {
    if (m_activeCallback)
        finishRequest({}, tr("Replaced by another file dialog"));

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        if (done)
            done({}, tr("Session D-Bus is unavailable for file chooser portal"));
        return;
    }

    const QString token = nextToken();
    QString sender = bus.baseService();
    sender.remove(':');
    sender.replace('.', '_');
    const QString predictedPath = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    m_activeCallback = std::move(done);
    m_activeRequestPath = predictedPath;
    bus.connect(kPortalService, predictedPath, kRequestIface, "Response", this,
                SLOT(onPortalResponse(uint, QVariantMap)));

    QVariantMap options;
    options.insert("handle_token", token);
    options.insert("modal", true);
    if (isSave && !suggestedName.isEmpty())
        options.insert("current_name", suggestedName);

    if (!patterns.isEmpty()) {
        PortalFilter filter;
        filter.name = filterLabel.isEmpty() ? tr("Vitals Traces") : filterLabel;
        for (const QString &pat : patterns)
            filter.rules.append({0u, pat});
        QList<PortalFilter> filters{filter};
        options.insert("filters", QVariant::fromValue(filters));
    }

    QString parentId;
    if (parentWindow && parentWindow->winId() != 0)
        parentId = QString("x11:%1").arg(QString::number(parentWindow->winId(), 16));

    QDBusMessage msg = QDBusMessage::createMethodCall(kPortalService, kPortalPath, kFileChooserIface,
                                                      isSave ? "SaveFile" : "OpenFile");
    msg << parentId << title << options;

    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
    m_pendingCall = watcher;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, predictedPath] {
        watcher->deleteLater();
        if (m_pendingCall == watcher)
            m_pendingCall = nullptr;
        QDBusPendingReply<QDBusObjectPath> reply(*watcher);
        if (reply.isError()) {
            finishRequest({}, reply.error().message());
            return;
        }
        const QString actualPath = reply.value().path();
        if (!actualPath.isEmpty() && actualPath != predictedPath && m_activeCallback) {
            QDBusConnection bus = QDBusConnection::sessionBus();
            bus.disconnect(kPortalService, predictedPath, kRequestIface, "Response", this,
                           SLOT(onPortalResponse(uint, QVariantMap)));
            m_activeRequestPath = actualPath;
            bus.connect(kPortalService, actualPath, kRequestIface, "Response", this,
                        SLOT(onPortalResponse(uint, QVariantMap)));
        }
    });
}

void PortalFilePicker::onPortalResponse(uint response, const QVariantMap &results) {
    if (response == 1) {
        // User cancelled cleanly; neither a chosen path nor an error.
        finishRequest({}, {});
        return;
    }
    if (response != 0) {
        finishRequest({}, tr("File dialog failed (portal response %1)").arg(response));
        return;
    }
    const QStringList uris = results.value("uris").toStringList();
    if (uris.isEmpty()) {
        finishRequest({}, {});
        return;
    }
    finishRequest(QUrl(uris.first()).toLocalFile(), {});
}

void PortalFilePicker::finishRequest(const QString &path, const QString &error) {
    if (!m_activeRequestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(kPortalService, m_activeRequestPath, kRequestIface,
                                                 "Response", this, SLOT(onPortalResponse(uint, QVariantMap)));
        m_activeRequestPath.clear();
    }
    if (m_pendingCall) {
        m_pendingCall->deleteLater();
        m_pendingCall = nullptr;
    }
    Callback cb = std::move(m_activeCallback);
    m_activeCallback = nullptr;
    if (cb)
        cb(path, error);
}
