#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <signal.h>

#include "backend.h"
#include "blackbox.h"
#include "cli.h"
#include "filepicker.h"
#include "footprint.h"
#include "probe.h"
#include "settings.h"
#include "telemetry.h"
#include "theme.h"
#include "translator.h"
#include "workloads.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFileInfo fi(path);
    if (!fi.absoluteDir().exists())
        QDir().mkpath(fi.absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakeFilePicker : public FilePicker {
public:
    explicit FakeFilePicker(QString nextSavePath, QString nextOpenPath = {}, QObject *parent = nullptr)
        : FilePicker(parent),
          m_savePath(std::move(nextSavePath)),
          m_openPath(std::move(nextOpenPath)) {}

    void openFile(QWindow *, const QString &, const QString &, const QStringList &, Callback done) override {
        ++openCalls;
        if (done)
            done(m_openPath, {});
    }

    void saveFile(QWindow *, const QString &, const QString &, const QString &, const QStringList &, Callback done) override {
        ++saveCalls;
        if (done)
            done(m_savePath, {});
    }

    int openCalls = 0;
    int saveCalls = 0;

private:
    QString m_savePath;
    QString m_openPath;
};

QByteArray makeSmbiosType17Record(quint32 sizeMb, quint8 memType, quint16 confSpeedMt) {
    QByteArray rec(0x58, '\0');
    rec[0] = 17;   // Type 17 Memory Device
    rec[1] = 0x58; // Struct length
    if (sizeMb >= 0x7FFF) {
        rec[0x0C] = static_cast<char>(0xFF);
        rec[0x0D] = static_cast<char>(0x7F);
        rec[0x1C] = static_cast<char>(sizeMb & 0xFF);
        rec[0x1D] = static_cast<char>((sizeMb >> 8) & 0xFF);
        rec[0x1E] = static_cast<char>((sizeMb >> 16) & 0xFF);
        rec[0x1F] = static_cast<char>((sizeMb >> 24) & 0xFF);
    } else {
        rec[0x0C] = static_cast<char>(sizeMb & 0xFF);
        rec[0x0D] = static_cast<char>((sizeMb >> 8) & 0xFF);
    }
    rec[0x12] = static_cast<char>(memType);
    rec[0x15] = static_cast<char>(confSpeedMt & 0xFF);
    rec[0x16] = static_cast<char>((confSpeedMt >> 8) & 0xFF);
    rec[0x54] = static_cast<char>(confSpeedMt & 0xFF);
    rec[0x55] = static_cast<char>((confSpeedMt >> 8) & 0xFF);
    rec.append('\0');
    rec.append('\0'); // End of strings
    return rec;
}

} // namespace

class VitalsTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void themePresetsAndMeterToggle() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.themeId(), QString("omarchy-live"));
        QVERIFY(!theme.isRetroPreset());
        QCOMPARE(theme.availableThemes().size(), 9);

        theme.setThemeId("pocket-matrix");
        QVERIFY(theme.isRetroPreset());
        QVERIFY(theme.light());
        QCOMPARE(theme.themeName(), QString("Pocket Matrix"));

        theme.setThemeId("turbo-dash");
        QVERIFY(!theme.light());
        QCOMPARE(theme.accent(), QColor("#FF2E2E"));

        QVERIFY(!theme.segmentedMeters());
        theme.toggleMeterStyle();
        QVERIFY(theme.segmentedMeters());
        theme.toggleMeterStyle();
        QVERIFY(!theme.segmentedMeters());
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void telemetryCollectsHonestStatesAndPeCores() {
        QTemporaryDir root;
        const QString proc = root.filePath("proc");
        const QString sys = root.filePath("sys");

        QVERIFY(write(proc + "/cpuinfo", "processor : 0\nmodel name : Test Hybrid CPU\n"));
        QVERIFY(write(sys + "/devices/cpu_core/cpus", "0-1\n"));
        QVERIFY(write(sys + "/devices/cpu_atom/cpus", "2-3\n"));
        for (int i = 0; i < 4; ++i) {
            QVERIFY(write(sys + QString("/devices/system/cpu/cpu%1/topology/core_id").arg(i),
                          QString::number(i).toUtf8()));
            QVERIFY(write(sys + QString("/devices/system/cpu/cpu%1/topology/physical_package_id").arg(i), "0"));
        }

        QVERIFY(write(proc + "/stat",
                      "cpu  100 0 0 100 0 0 0 0 0 0\n"
                      "cpu0 50 0 0 50 0 0 0 0 0 0\n"
                      "cpu1 50 0 0 50 0 0 0 0 0 0\n"
                      "cpu2 50 0 0 50 0 0 0 0 0 0\n"
                      "cpu3 50 0 0 50 0 0 0 0 0 0\n"));
        QVERIFY(write(proc + "/meminfo",
                      "MemTotal:       16777216 kB\n"
                      "MemAvailable:    8388608 kB\n"
                      "SwapTotal:       2097152 kB\n"
                      "SwapFree:        1048576 kB\n"));
        QVERIFY(write(sys + "/block/zram0/mm_stat", "104857600 52428800 52428800 0 52428800 0 0 0\n"));
        QVERIFY(write(proc + "/pressure/cpu", "some avg10=1.50 avg60=0.50 avg300=0.10 total=100\n"));
        QVERIFY(write(proc + "/pressure/memory",
                      "some avg10=2.25 avg60=1.00 avg300=0.20 total=200\n"
                      "full avg10=0.50 avg60=0.10 avg300=0.05 total=50\n"));
        QVERIFY(write(proc + "/pressure/io",
                      "some avg10=0.75 avg60=0.10 avg300=0.01 total=30\n"
                      "full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n"));
        QVERIFY(write(proc + "/diskstats", "259 0 nvme0n1 100 0 2048 10 50 0 1024 10 0 20 20 0 0 0 0 0 0\n"));
        QVERIFY(write(proc + "/net/dev",
                      "Inter-|   Receive | Transmit\n"
                      " face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop\n"
                      "  eth0: 1000000 100 0 0 0 0 0 0 500000 50 0 0 0 0 0 0\n"));

        // Restricted RAPL file (chmod 000) -> SensorState::Restricted
        const QString raplFile = sys + "/class/powercap/intel-rapl:0/energy_uj";
        QVERIFY(write(raplFile, "123456\n"));
        QVERIFY(QFile::setPermissions(raplFile, QFile::Permissions{}));

        TelemetryCollector collector({proc, sys, false});
        collector.sample(); // baseline
        QTest::qWait(80);
        // Second tick: P-cores busy, E-cores idle
        QVERIFY(write(proc + "/stat",
                      "cpu  150 0 0 150 0 0 0 0 0 0\n"
                      "cpu0 130 0 0 70 0 0 0 0 0 0\n"
                      "cpu1 130 0 0 70 0 0 0 0 0 0\n"
                      "cpu2 50 0 0 150 0 0 0 0 0 0\n"
                      "cpu3 50 0 0 150 0 0 0 0 0 0\n"));
        const TelemetrySample s = collector.sample();

        QCOMPARE(s.cpuTotal.state, SensorState::Measured);
        QCOMPARE(s.pCoreCount, 2);
        QCOMPARE(s.eCoreCount, 2);
        QCOMPARE(s.pCoreAvg.state, SensorState::Measured);
        QVERIFY(s.pCoreAvg.value > s.eCoreAvg.value);
        QCOMPARE(s.ramTotalMb.state, SensorState::Measured);
        QCOMPARE(s.zramOrigMb.state, SensorState::Measured);
        QCOMPARE(s.psiCpuSome10.value, 1.5);
        QCOMPARE(s.cpuPowerW.state, SensorState::Restricted);
        QCOMPARE(s.gpuUtil.state, SensorState::Unavailable);

        // SMBIOS Type 17 parser test
        QByteArray dmi = makeSmbiosType17Record(32768, 0x22, 6400) + makeSmbiosType17Record(32768, 0x22, 6400);
        double mt = 0.0;
        const QString spec = TelemetryCollector::parseSmbiosMemorySpec(dmi, &mt);
        QCOMPARE(mt, 6400.0);
        QVERIFY(spec.contains("DDR5"));
        QVERIFY(spec.contains("2x 32 GiB"));
        QVERIFY(spec.contains("6400 MT/s"));

        // DRM fdinfo parser test
        QString drv, cid;
        double vMb = 0.0, gMb = 0.0;
        quint64 eng = 0;
        const QString fdinfo = "drm-driver:\tamdgpu\ndrm-client-id:\t9\ndrm-memory-vram:\t512 MiB\ndrm-memory-gtt:\t2048 KiB\ndrm-engine-gfx:\t45000000 ns\n";
        QVERIFY(TelemetryCollector::parseDrmFdInfo(fdinfo, &drv, &cid, &vMb, &gMb, &eng));
        QCOMPARE(drv, QString("amdgpu"));
        QCOMPARE(cid, QString("9"));
        QCOMPARE(vMb, 512.0);
        QCOMPARE(gMb, 2.0);
        QCOMPARE(eng, quint64(45000000));
    }

    void blackBoxRingBufferGapsSpikesAndExportImport() {
        BlackBoxBuffer buf(5);
        TelemetrySample base;
        base.timestampMs = 1000000;
        base.monotonicMs = 1000;
        base.cpuTotal = {15.0, SensorState::Measured, "%", "test"};
        base.ramTotalMb = {16384.0, SensorState::Measured, "MiB", "test"};
        base.ramUsedMb = {4096.0, SensorState::Measured, "MiB", "test"};

        buf.append(base, 1000);

        // High CPU spike with culprit
        TelemetrySample spike = base;
        spike.timestampMs = 1001000;
        spike.monotonicMs = 2000;
        spike.cpuTotal = {94.0, SensorState::Measured, "%", "test"};
        spike.topProcesses = {{4242, 999, "clang++", 312.0, 480.0, "R"}};
        buf.append(spike, 1000);

        const auto verdict = BlackBoxBuffer::analyzeVerdict(buf.latest());
        QCOMPARE(verdict.category, QString("CPU"));
        QCOMPARE(verdict.culpritName, QString("clang++"));

        // Recording gap (5000ms jump)
        TelemetrySample afterGap = base;
        afterGap.timestampMs = 1006000;
        afterGap.monotonicMs = 7000;
        buf.append(afterGap, 1000);
        QVERIFY(buf.latest().gapBefore);
        QVERIFY(buf.latest().spikeTags.contains("Sample Gap"));

        const auto events = buf.spikesSince(0);
        QCOMPARE(events.size(), 2);

        // Export & import round-trip
        QTemporaryDir dir;
        const QString tracePath = dir.filePath("test.vitals.json");
        QString err;
        QVERIFY(BlackBoxBuffer::exportTrace(tracePath, buf.samples(), BlackBoxBuffer::hostMetadata(&spike), &err));
        QList<TelemetrySample> loaded;
        QVariantMap meta;
        QVERIFY(BlackBoxBuffer::importTrace(tracePath, &loaded, &meta, &err));
        QCOMPARE(loaded.size(), 3);
        QVERIFY(loaded[2].gapBefore);
        QCOMPARE(loaded[1].topProcesses.first().name, QString("clang++"));

        // Trace diffing & coredump filename parsing
        const QVariantMap diff = BlackBoxBuffer::diffTraces({base}, {spike});
        QVERIFY(diff.value("valid").toBool());
        QVERIFY(diff.value("deltaCpuAvg").toDouble() > 50.0);

        QTemporaryDir dumpDir;
        QVERIFY(write(dumpDir.filePath("core.app.worker.1000.0cd2fab5.7777.1765140005000000.zst"), "x"));
        const auto crashes = BlackBoxBuffer::scanRecentCoredumps(dumpDir.path(), 0);
        QCOMPARE(crashes.size(), 1);
        QCOMPARE(crashes.first().comm, QString("app.worker"));
        QCOMPARE(crashes.first().pid, qint64(7777));
    }

    void footprintAndProbeWorkCleanly() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("sub/big.bin"), QByteArray(1024 * 256, 'A')));
        QVERIFY(write(dir.filePath("small.txt"), "hello"));
        const TreemapResult tm = FootprintCollector::scanDirectory(dir.path());
        QVERIFY(tm.totalBytes >= 1024 * 256);
        QVERIFY(!tm.children.isEmpty());
        QCOMPARE(tm.children.first().name, QString("sub"));

        // Pacman local DB parser
        QTemporaryDir pkgDir;
        QVERIFY(write(pkgDir.filePath("mesa-25.0/desc"),
                      "%NAME%\nmesa\n\n%VERSION%\n25.0-1\n\n%DESC%\nOpenGL library\n\n%SIZE%\n52428800\n"));
        const auto pkgs = FootprintCollector::collectPackages(pkgDir.path());
        QCOMPARE(pkgs.size(), 1);
        QCOMPARE(pkgs.first().name, QString("mesa"));
        QCOMPARE(pkgs.first().sizeMb, 50.0);

        // Sanity probes
        const ProbeResult cpuP = ProbeRunner::runCpuProbe(250);
        QVERIFY(cpuP.scoreValue > 0.0);
        const ProbeResult memP = ProbeRunner::runMemoryProbe(250);
        QVERIFY(memP.scoreValue > 0.0);
        const ProbeResult diskP = ProbeRunner::runDiskProbe(dir.path());
        QVERIFY(diskP.scoreValue > 0.0);
    }

    void daemonSocketServesHistorySnapshotAndSpikes() {
        QTemporaryDir dir;
        const QString sockPath = dir.filePath("vitalsd.sock");
        VitalsDaemonServer server(sockPath, {}, 60000);
        QString err;
        QVERIFY2(server.start(&err), qPrintable(err));
        QCOMPARE(server.sampleCount(), 1);

        QLocalSocket client;
        client.connectToServer(sockPath);
        QTRY_COMPARE(client.state(), QLocalSocket::ConnectedState);

        auto sendAndRead = [&](const QByteArray &cmd) -> QJsonObject {
            client.write(cmd + "\n");
            client.flush();
            if (!QTest::qWaitFor([&] { return client.canReadLine(); }, 2000))
                return {};
            return QJsonDocument::fromJson(client.readLine().trimmed()).object();
        };

        QCOMPARE(sendAndRead("PING").value("type").toString(), QString("ok"));
        const QJsonObject snap = sendAndRead("SNAPSHOT");
        QCOMPARE(snap.value("type").toString(), QString("snapshot"));
        QVERIFY(snap.value("daemonActive").toBool());

        const QJsonObject hist = sendAndRead("HISTORY");
        QCOMPARE(hist.value("type").toString(), QString("history"));
        QCOMPARE(hist.value("samples").toArray().size(), 1);

        const QJsonObject spikes = sendAndRead("SPIKES 600");
        QCOMPARE(spikes.value("type").toString(), QString("spikes"));
        QVERIFY(spikes.value("daemonActive").toBool());
    }

    void workloadsParsesCgroupsSocketsAndRejectsPidReuse() {
        QCOMPARE(WorkloadCollector::extractAppNameFromCgroup(
                     "/user.slice/user-1000.slice/user@1000.service/app.slice/app-org.mozilla.firefox-12345.scope"),
                 QString("firefox"));
        QCOMPARE(WorkloadCollector::decodeTcpState("0A"), QString("LISTEN"));
        QCOMPARE(WorkloadCollector::decodeProcNetAddress("0100007F", false), QString("127.0.0.1"));

        // Spawn a real child process and verify pidfd + (pid, starttime) safety
        QProcess child;
        child.start("sleep", {"30"});
        QVERIFY(child.waitForStarted(2000));
        const qint64 pid = child.processId();

        WorkloadCollector wc("/proc");
        const ProcessDetail detail = wc.inspectProcess(pid, 0);
        QVERIFY(detail.valid);
        QCOMPARE(detail.pid, pid);
        QVERIFY(detail.starttime > 0);

        // Wrong starttime must reject signal cleanly without touching the live child
        const SignalResult wrongRes = wc.sendSafeSignal(pid, detail.starttime + 12345, SIGTERM);
        QVERIFY(!wrongRes.ok);
        QVERIFY(wrongRes.pidReused);
        QCOMPARE(child.state(), QProcess::Running);

        // Exact (pid, starttime) delivers SIGTERM safely via pidfd
        const SignalResult okRes = wc.sendSafeSignal(pid, detail.starttime, SIGTERM);
        QVERIFY2(okRes.ok, qPrintable(okRes.message));
        QVERIFY(child.waitForFinished(3000));
    }

    void settingsPersistsDaemonServiceAndBindingsWithBackupAndRestore() {
        QTemporaryDir dir;
        const QString fakeCtl = dir.filePath("systemctl");
        QVERIFY(write(fakeCtl, "#!/bin/bash\nexit 0\n"));
        QFile::setPermissions(fakeCtl, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        const QString bindingsPath = dir.filePath("bindings.lua");
        QVERIFY(write(bindingsPath, "-- existing user binding\no.bind(\"SUPER + K\", \"Keep\", \"echo hi\")\n"));

        SettingsPaths paths;
        paths.configFile = dir.filePath("settings.json");
        paths.systemdUserDir = dir.filePath("systemd/user");
        paths.bindingsLuaFile = bindingsPath;
        paths.systemctlBin = fakeCtl;
        paths.hyprctlBin = fakeCtl; // avoids talking to real compositor during test
        paths.executablePath = "/usr/bin/vitals";

        Settings settings(paths);
        settings.setThemeId("8bit-cartridge");
        settings.setMeterStyle("segmented");

        // Reload from disk verifies persistence
        Settings reloaded(paths);
        QCOMPARE(reloaded.themeId(), QString("8bit-cartridge"));
        QCOMPARE(reloaded.meterStyle(), QString("segmented"));

        // Daemon toggle writes & removes vitalsd.service
        settings.setDaemonServiceEnabled(true);
        QTRY_VERIFY(settings.daemonServiceEnabled());
        QVERIFY(QFileInfo::exists(dir.filePath("systemd/user/vitalsd.service")));
        settings.setDaemonServiceEnabled(false);
        QTRY_VERIFY(!settings.daemonServiceEnabled());
        QVERIFY(!QFileInfo::exists(dir.filePath("systemd/user/vitalsd.service")));

        // Super+Shift+T toggle creates backup, injects block, and restores cleanly
        settings.setSuperShiftTBound(true);
        QVERIFY(settings.superShiftTBound());
        QFile f1(bindingsPath);
        QVERIFY(f1.open(QIODevice::ReadOnly));
        const QString boundText = QString::fromUtf8(f1.readAll());
        QVERIFY(boundText.contains("SUPER + SHIFT + T"));
        QVERIFY(boundText.contains("existing user binding"));
        QVERIFY(!QDir(dir.path()).entryList({"bindings.lua.bak-vitals-*"}, QDir::Files).isEmpty());

        settings.setSuperShiftTBound(false);
        QVERIFY(!settings.superShiftTBound());
        QFile f2(bindingsPath);
        QVERIFY(f2.open(QIODevice::ReadOnly));
        const QString restoredText = QString::fromUtf8(f2.readAll());
        QVERIFY(!restoredText.contains("SUPER + SHIFT + T"));
        QVERIFY(restoredText.contains("existing user binding"));

        // Sensor access helper script must write complete udev (%S%p) and tmpfiles rules without printf truncation
        const QString fakePkexec = dir.filePath("pkexec");
        QVERIFY(write(fakePkexec, "#!/bin/bash\nexec \"$@\"\n"));
        QFile::setPermissions(fakePkexec, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        SettingsPaths spPaths = paths;
        spPaths.pkexecBin = fakePkexec;
        spPaths.udevRuleFile = dir.filePath("etc/udev/rules.d/60-vitals-sensors.rules");
        spPaths.tmpfilesRuleFile = dir.filePath("etc/tmpfiles.d/vitals-sensors.conf");
        spPaths.raplEnergyFile = dir.filePath("missing-rapl");
        spPaths.dmiTableFile = dir.filePath("missing-dmi");
        Settings sensorSettings(spPaths);
        sensorSettings.enableSensorAccess();
        QTRY_VERIFY(!sensorSettings.sensorAccessBusy());
        QVERIFY(sensorSettings.sensorAccessEnabled());
        QFile udevF(spPaths.udevRuleFile);
        QVERIFY(udevF.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(udevF.readAll()).contains("%S%p/energy_uj"));
        QVERIFY(QFileInfo::exists(spPaths.tmpfilesRuleFile));
        sensorSettings.revokeSensorAccess();
        QTRY_VERIFY(!sensorSettings.sensorAccessBusy());
        QVERIFY(!QFileInfo::exists(spPaths.udevRuleFile));
        QVERIFY(!QFileInfo::exists(spPaths.tmpfilesRuleFile));
    }

    void cliHeadlessCommandsWorkWithoutDisplay() {
        const QString exe = QCoreApplication::applicationDirPath() + "/vitals";
        QVERIFY2(QFileInfo::exists(exe), qPrintable(exe));
        QCOMPARE(Cli::parseDurationSeconds("10m"), 600);
        QCOMPARE(Cli::parseDurationSeconds("1h"), 3600);
        QCOMPARE(Cli::parseDurationSeconds("45s"), 45);

        QTemporaryDir dir;
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.remove("DISPLAY");
        env.remove("WAYLAND_DISPLAY");
        proc.setProcessEnvironment(env);

        proc.start(exe, {"--version"});
        QVERIFY(proc.waitForFinished(3000));
        QCOMPARE(proc.exitCode(), 0);
        QVERIFY(proc.readAllStandardOutput().contains("vitals 0.2.1"));

        proc.start(exe, {"snapshot", "--json", "--socket", dir.filePath("missing.sock")});
        QVERIFY(proc.waitForFinished(5000));
        QCOMPARE(proc.exitCode(), 0);
        const QJsonObject snap = QJsonDocument::fromJson(proc.readAllStandardOutput()).object();
        QVERIFY(snap.value("sample").isObject());
        QVERIFY(snap.value("verdict").isObject());

        const QString traceOut = dir.filePath("cli.vitals.json");
        proc.start(exe, {"export", traceOut, "--json", "--socket", dir.filePath("missing.sock")});
        QVERIFY(proc.waitForFinished(5000));
        QCOMPARE(proc.exitCode(), 0);
        QVERIFY(QFileInfo::exists(traceOut));

        // Test spikes query against live VitalsDaemonServer (pump event loop so server accepts)
        const QString sock = dir.filePath("daemon.sock");
        VitalsDaemonServer server(sock, {}, 60000);
        QVERIFY(server.start());
        proc.start(exe, {"spikes", "--since", "10m", "--json", "--socket", sock});
        QTRY_COMPARE_WITH_TIMEOUT(proc.state(), QProcess::NotRunning, 5000);
        QCOMPARE(proc.exitCode(), 0);
        const QJsonObject sp = QJsonDocument::fromJson(proc.readAllStandardOutput()).object();
        QVERIFY(sp.value("daemonActive").toBool());

        // Test vitals skill install
        const QString skillOutDir = dir.filePath("agent-skill");
        proc.start(exe, {"skill", "install", "--dir", skillOutDir, "--json"});
        QVERIFY(proc.waitForFinished(3000));
        QCOMPARE(proc.exitCode(), 0);
        QVERIFY(QFileInfo::exists(skillOutDir + "/SKILL.md"));
    }

    void windowLoadsSwitchesWorkspacesThemesAndMeters() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        SettingsPaths sp;
        sp.configFile = dir.filePath("settings.json");
        sp.systemdUserDir = dir.filePath("systemd/user");
        sp.bindingsLuaFile = dir.filePath("bindings.lua");
        Settings settings(sp);

        const QString exportTarget = dir.filePath("ui-export.vitals.json");
        FakeFilePicker picker(exportTarget);
        BackendOptions opts;
        opts.enableBackgroundTimers = false;
        Backend backend(&theme, &settings, &picker, opts);

        TelemetrySample s;
        s.timestampMs = 1765140000000LL;
        s.monotonicMs = 1000;
        s.cpuModel = "Test Ryzen";
        s.totalCoreCount = 8;
        s.physicalCoreCount = 4;
        s.cpuTotal = {42.5, SensorState::Measured, "%", "test"};
        s.gpuName = "Test Radeon";
        s.gpuUtil = {25.0, SensorState::Measured, "%", "test"};
        s.gpuVramUsedMb = {1024.0, SensorState::Measured, "MiB", "test"};
        s.gpuVramTotalMb = {8192.0, SensorState::Measured, "MiB", "test"};
        s.ramTotalMb = {32768.0, SensorState::Measured, "MiB", "test"};
        s.ramUsedMb = {12288.0, SensorState::Measured, "MiB", "test"};
        s.cpuPowerW = {0.0, SensorState::Restricted, "W", "Restricted"};
        s.topProcesses = {{1234, 55, "compiler", 75.0, 512.0, "R"}};
        backend.pushSampleForTest(s);

        backend.setWorkloadsForTest(
            {{1234, 55, 999, "compiler", "clang++ main.cpp", "aw", "R", "/app-compiler.scope", "compiler", 4, 75.0, 512.0}},
            {{"app-compiler.scope", "compiler", "/app-compiler.scope", 1, 4, 75.0, 512.0, 1234, 999}},
            {{"vitalsd.service", "Vitals Daemon", "loaded", "active", "running", "user", 0}});

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("settings", &settings);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Workspace navigation via keys 1..5
        auto *stack = item(window->contentItem(), "workspaceStack");
        QVERIFY(stack);
        QCOMPARE(stack->property("currentIndex").toInt(), 0);
        backend.setFocusedCard("cpu");
        QCOMPARE(backend.focusedCard(), QString("cpu"));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(backend.focusedCard(), QString());

        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(stack->property("currentIndex").toInt(), 1);
        QTest::keyClick(window, Qt::Key_4);
        QCOMPARE(stack->property("currentIndex").toInt(), 3);
        QTest::keyClick(window, Qt::Key_5);
        QCOMPARE(stack->property("currentIndex").toInt(), 4);
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(stack->property("currentIndex").toInt(), 2);

        // Search disables single-key shortcuts while typing
        QTest::keyClick(window, Qt::Key_Slash);
        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(search);
        QTRY_VERIFY(search->hasActiveFocus());
        for (const char ch : {'c', 'o', 'm', 'p', '1', 'q'})
            QTest::keyClick(window, ch);
        QCOMPARE(backend.workloadSearch(), QString("comp1q"));
        QCOMPARE(stack->property("currentIndex").toInt(), 2); // typing 1/q did not switch workspace or quit
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!search->hasActiveFocus());

        // Meter style toggle (M) & Theme cycle (T) & Pause (Space)
        QVERIFY(!theme.segmentedMeters());
        QTest::keyClick(window, Qt::Key_M);
        QVERIFY(theme.segmentedMeters());

        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(theme.themeId(), QString("8bit-cartridge"));

        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.paused());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.paused());

        // Help & Settings popups
        auto *help = window->findChild<QObject *>("helpPopup");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        auto *settingsPopup = window->findChild<QObject *>("settingsPopup");
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(settingsPopup->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settingsPopup->property("visible").toBool());

        // Export trace via FilePicker hook
        backend.exportTrace(window);
        QCOMPARE(picker.saveCalls, 1);
        QVERIFY(QFileInfo::exists(exportTarget));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(VitalsTests)
#include "vitals_tests.moc"
