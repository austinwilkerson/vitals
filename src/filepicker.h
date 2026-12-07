#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class QWindow;

// Abstract file picker interface so tests can inject a deterministic fake
// instead of opening desktop portal dialogs.
class FilePicker : public QObject {
    Q_OBJECT

public:
    using Callback = std::function<void(const QString &path, const QString &error)>;

    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openFile(QWindow *parentWindow, const QString &title, const QString &filterLabel,
                          const QStringList &patterns, Callback done) = 0;

    virtual void saveFile(QWindow *parentWindow, const QString &title, const QString &suggestedName,
                          const QString &filterLabel, const QStringList &patterns, Callback done) = 0;
};
