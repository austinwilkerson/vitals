#pragma once

#include "filepicker.h"

#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QPointer>

// xdg-desktop-portal FileChooser implementation modelled after Omacut
// (MIT, David Heinemeier Hansson). Survives portal restarts or missing
// service cleanly without hanging or falling back to Qt's non-native dialog.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void openFile(QWindow *parentWindow, const QString &title, const QString &filterLabel,
                  const QStringList &patterns, Callback done) override;

    void saveFile(QWindow *parentWindow, const QString &title, const QString &suggestedName,
                  const QString &filterLabel, const QStringList &patterns, Callback done) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    void invokeChooser(bool isSave, QWindow *parentWindow, const QString &title,
                       const QString &suggestedName, const QString &filterLabel,
                       const QStringList &patterns, Callback done);
    void finishRequest(const QString &path, const QString &error);
    QString nextToken();

    QDBusServiceWatcher m_portalWatcher;
    QString m_activeRequestPath;
    Callback m_activeCallback;
    QPointer<QDBusPendingCallWatcher> m_pendingCall;
    int m_tokenCounter = 0;
};
