#pragma once

#include <QString>
#include <QStringList>

// Handles headless CLI subcommands (--daemon, snapshot, spikes, export,
// --help, --version) before QGuiApplication is instantiated.
class Cli {
public:
    static bool isHeadlessCommand(const QStringList &args);
    static int runHeadless(int argc, char *argv[]);
    static qint64 parseDurationSeconds(const QString &spec);
};
