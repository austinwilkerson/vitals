#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSaveFile>
#include <csignal>
#include <cstdio>
#include <thread>

#include "blackbox.h"
#include "telemetry.h"

namespace {

bool queryDaemon(const QString &socketPath, const QByteArray &command, QJsonObject &outObj) {
    if (!QFileInfo::exists(socketPath))
        return false;
    QLocalSocket sock;
    sock.connectToServer(socketPath);
    if (!sock.waitForConnected(250))
        return false;
    sock.write(command + "\n");
    sock.flush();
    if (!sock.waitForReadyRead(1000))
        return false;
    QByteArray buf = sock.readAll();
    while (!buf.endsWith('\n') && sock.waitForReadyRead(200))
        buf += sock.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(buf.trimmed());
    if (!doc.isObject())
        return false;
    outObj = doc.object();
    return true;
}

TelemetrySample collectFreshTwoStepSample() {
    TelemetryCollector collector;
    collector.sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    return collector.sample();
}

void printHelp() {
    std::fprintf(stdout,
                 "Vitals — Linux-native system monitor & always-on performance black box\n\n"
                 "Usage:\n"
                 "  vitals [trace.vitals.json]           Launch desktop GUI\n"
                 "  vitals --daemon [--socket <path>]    Run always-on background recorder\n"
                 "  vitals snapshot [--json]             Print current telemetry snapshot & verdict\n"
                 "  vitals spikes [--since <dur>] [--json]  Query recorded spikes from vitalsd\n"
                 "  vitals export <file> [--json]        Export .vitals.json trace\n"
                 "  vitals skill install [--dir <path>]  Install agent SKILL.md for Vitals CLI\n"
                 "  vitals --help | --version            Show help or version\n\n"
                 "Durations: 30s, 10m, 1h (default 10m)\n");
}

} // namespace

qint64 Cli::parseDurationSeconds(const QString &spec) {
    static const QRegularExpression re(R"(^\s*(\d+)\s*([smhd]?)\s*$)", QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(spec);
    if (!m.hasMatch())
        return -1;
    const qint64 n = m.captured(1).toLongLong();
    const QString unit = m.captured(2).toLower();
    if (unit == "h") return n * 3600;
    if (unit == "d") return n * 86400;
    if (unit == "m") return n * 60;
    return n;
}

bool Cli::isHeadlessCommand(const QStringList &args) {
    if (args.size() <= 1)
        return false;
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args.at(i);
        if (a == "--help" || a == "-h" || a == "--version" || a == "-v"
            || a == "--daemon" || a == "daemon" || a == "snapshot"
            || a == "spikes" || a == "export" || a == "skill") {
            return true;
        }
    }
    return false;
}

int Cli::runHeadless(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("vitals");
    app.setApplicationVersion("0.2.0");

    const QStringList args = app.arguments();
    QString socketPath = VitalsDaemonServer::defaultSocketPath();
    QString skillDir;
    bool asJson = false;
    QString sinceSpec = "10m";
    QString cmd;
    QStringList positional;

    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args.at(i);
        if (a == "--help" || a == "-h") {
            printHelp();
            return 0;
        }
        if (a == "--version" || a == "-v") {
            std::fprintf(stdout, "vitals %s\n", qPrintable(app.applicationVersion()));
            return 0;
        }
        if (a == "--json") {
            asJson = true;
        } else if (a == "--socket" && i + 1 < args.size()) {
            socketPath = args.at(++i);
        } else if (a == "--since" && i + 1 < args.size()) {
            sinceSpec = args.at(++i);
        } else if (a == "--dir" && i + 1 < args.size()) {
            skillDir = args.at(++i);
        } else if ((a == "--daemon" || a == "daemon" || a == "snapshot" || a == "spikes"
                    || a == "export" || a == "skill")
                   && cmd.isEmpty()) {
            cmd = (a == "--daemon") ? "daemon" : a;
        } else if (!a.startsWith('-')) {
            positional << a;
        } else {
            std::fprintf(stderr, "Unknown option: %s\n", qPrintable(a));
            return 1;
        }
    }

    if (cmd == "daemon") {
        VitalsDaemonServer server(socketPath);
        QString err;
        if (!server.start(&err)) {
            std::fprintf(stderr, "vitalsd error: %s\n", qPrintable(err));
            return 1;
        }
        std::signal(SIGTERM, [](int) { QCoreApplication::quit(); });
        std::signal(SIGINT, [](int) { QCoreApplication::quit(); });
        return app.exec();
    }

    if (cmd == "snapshot") {
        QJsonObject resp;
        if (!queryDaemon(socketPath, "SNAPSHOT", resp)) {
            const TelemetrySample s = collectFreshTwoStepSample();
            const BottleneckVerdict v = BlackBoxBuffer::analyzeVerdict(s);
            resp.insert("type", "snapshot");
            resp.insert("daemonActive", false);
            resp.insert("sample", QJsonObject::fromVariantMap(s.toMap()));
            resp.insert("verdict", QJsonObject::fromVariantMap(v.toMap()));
            resp.insert("host", QJsonObject::fromVariantMap(BlackBoxBuffer::hostMetadata(&s)));
        }

        if (asJson) {
            std::fprintf(stdout, "%s\n", QJsonDocument(resp).toJson(QJsonDocument::Indented).constData());
        } else {
            const QJsonObject v = resp.value("verdict").toObject();
            const QJsonObject s = resp.value("sample").toObject();
            std::fprintf(stdout, "Vitals (%s)\nVerdict: %s\nCPU: %.1f%% (%s)\nRAM: %.0f / %.0f MiB (%s)\n",
                         resp.value("daemonActive").toBool() ? "vitalsd" : "direct",
                         qPrintable(v.value("summary").toString()),
                         s.value("cpuTotal").toObject().value("value").toDouble(),
                         qPrintable(s.value("cpuTotal").toObject().value("state").toString()),
                         s.value("ramUsedMb").toObject().value("value").toDouble(),
                         s.value("ramTotalMb").toObject().value("value").toDouble(),
                         qPrintable(s.value("ramUsedMb").toObject().value("state").toString()));
        }
        return 0;
    }

    if (cmd == "spikes") {
        const qint64 sinceSec = parseDurationSeconds(sinceSpec);
        if (sinceSec <= 0) {
            std::fprintf(stderr, "Invalid duration: %s\n", qPrintable(sinceSpec));
            return 1;
        }
        QJsonObject resp;
        if (!queryDaemon(socketPath, QString("SPIKES %1").arg(sinceSec).toUtf8(), resp)) {
            QJsonObject errObj;
            errObj.insert("daemonActive", false);
            errObj.insert("sinceSec", sinceSec);
            errObj.insert("spikes", QJsonArray());
            errObj.insert("error", "vitalsd daemon is not running");
            if (asJson)
                std::fprintf(stdout, "%s\n", QJsonDocument(errObj).toJson(QJsonDocument::Indented).constData());
            std::fprintf(stderr, "Error: vitalsd daemon is not running on %s\n", qPrintable(socketPath));
            return 1;
        }

        if (asJson) {
            std::fprintf(stdout, "%s\n", QJsonDocument(resp).toJson(QJsonDocument::Indented).constData());
        } else {
            const QJsonArray arr = resp.value("spikes").toArray();
            std::fprintf(stdout, "Spikes in last %llds: %lld\n", static_cast<long long>(sinceSec),
                         static_cast<long long>(arr.size()));
            for (const QJsonValue &val : arr) {
                const QJsonObject e = val.toObject();
                std::fprintf(stdout, "  [%s] %s\n", qPrintable(e.value("category").toString()),
                             qPrintable(e.value("summary").toString()));
            }
        }
        return 0;
    }

    if (cmd == "export") {
        if (positional.isEmpty()) {
            std::fprintf(stderr, "Usage: vitals export <file.vitals.json> [--json]\n");
            return 1;
        }
        const QString outPath = positional.first();
        QList<TelemetrySample> samples;
        QVariantMap hostMeta;
        bool fromDaemon = false;

        QJsonObject resp;
        if (queryDaemon(socketPath, "HISTORY", resp)) {
            fromDaemon = true;
            const QJsonArray arr = resp.value("samples").toArray();
            for (const QJsonValue &v : arr) {
                if (v.isObject())
                    samples.append(TelemetrySample::fromMap(v.toObject().toVariantMap()));
            }
        }
        if (samples.isEmpty()) {
            const TelemetrySample s = collectFreshTwoStepSample();
            samples.append(s);
            hostMeta = BlackBoxBuffer::hostMetadata(&s);
        } else {
            hostMeta = BlackBoxBuffer::hostMetadata(&samples.constLast());
        }

        QString err;
        if (!BlackBoxBuffer::exportTrace(outPath, samples, hostMeta, &err)) {
            std::fprintf(stderr, "Export failed: %s\n", qPrintable(err));
            return 1;
        }

        if (asJson) {
            QJsonObject out;
            out.insert("ok", true);
            out.insert("path", outPath);
            out.insert("samples", samples.size());
            out.insert("source", fromDaemon ? "daemon" : "snapshot");
            std::fprintf(stdout, "%s\n", QJsonDocument(out).toJson(QJsonDocument::Indented).constData());
        } else {
            std::fprintf(stdout, "Exported %lld sample(s) to %s\n", static_cast<long long>(samples.size()),
                         qPrintable(outPath));
        }
        return 0;
    }

    if (cmd == "skill") {
        if (positional.isEmpty() || positional.first() != "install") {
            std::fprintf(stderr, "Usage: vitals skill install [--dir <path>]\n");
            return 1;
        }
        const QString base = skillDir.isEmpty() ? (QDir::homePath() + "/.config/agents/skills/vitals") : skillDir;
        if (!QDir().mkpath(base)) {
            std::fprintf(stderr, "Cannot create skill directory: %s\n", qPrintable(base));
            return 1;
        }
        const QString skillFile = base + "/SKILL.md";
        const QByteArray content =
            "---\n"
            "name: vitals\n"
            "description: Query live Linux telemetry, bottleneck verdicts, recent spikes, and .vitals.json traces via the vitals CLI.\n"
            "---\n\n"
            "# Vitals CLI for Agents\n\n"
            "Use `vitals` headlessly (no display needed) to diagnose performance issues:\n\n"
            "- `vitals snapshot --json` — live telemetry, honest `Measured`/`Unavailable`/`Restricted` states, and plain-English bottleneck verdict.\n"
            "- `vitals spikes --since 10m --json` — recent CPU/GPU/Memory/I/O/Thermal spikes and recording gaps from `vitalsd`.\n"
            "- `vitals export <file.vitals.json> --json` — export rolling Black Box history atomically for sharing or diffing.\n";
        QSaveFile f(skillFile);
        f.setDirectWriteFallback(false);
        if (!f.open(QIODevice::WriteOnly) || f.write(content) != content.size() || !f.commit()) {
            std::fprintf(stderr, "Failed to write %s: %s\n", qPrintable(skillFile), qPrintable(f.errorString()));
            return 1;
        }
        if (asJson) {
            QJsonObject out{{"ok", true}, {"path", skillFile}};
            std::fprintf(stdout, "%s\n", QJsonDocument(out).toJson(QJsonDocument::Indented).constData());
        } else {
            std::fprintf(stdout, "Installed Vitals agent skill at %s\n", qPrintable(skillFile));
        }
        return 0;
    }

    printHelp();
    return 1;
}
