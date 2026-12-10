#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <csignal>

#include "backend.h"
#include "scanner.h"
#include "theme.h"
#include "translator.h"

// A made-up machine in a temp folder: a /proc tree, launcher entries, and a
// hyprctl that answers from two files.
struct Machine {
    QTemporaryDir dir;
    QSet<qint64> tray;
    QList<QPair<qint64, int>> signalsSent;

    Machine() {
        QDir(dir.path()).mkpath("proc");
        QDir(dir.path()).mkpath("applications");
        write("proc/uptime", "1000.00 900.00\n");
        write("proc/meminfo", "MemTotal:       16384000 kB\nMemFree:  100 kB\nMemAvailable:    8192000 kB\n");
        cpu(0);
        write("clients.json", "[]");
        write("layers.json", "{}");
        write("hyprctl", "#!/bin/sh\ncat \"" + dir.path().toUtf8() + "/$2.json\"\n");
        QFile::setPermissions(dir.filePath("hyprctl"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        desktop("discord", "Discord", "/usr/bin/discord");
        desktop("org.telegram.desktop", "Telegram", "Telegram -- %U");
        desktop("notes", "Notes", "notes");
    }

    void write(const QString &name, const QByteArray &contents) {
        QFile file(dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

    // The machine's four cores have worked this many seconds in all.
    void cpu(double busySeconds) {
        const QByteArray ticks = QByteArray::number(qint64(busySeconds * sysconf(_SC_CLK_TCK)));
        write("proc/stat", "cpu  " + ticks + " 0 0 5000 100 0 0 0 0 0\ncpu0 1 0 0 0\ncpu1 1 0 0 0\ncpu2 1 0 0 0\ncpu3 1 0 0 0\nintr 5\n");
    }

    void desktop(const QString &id, const QString &name, const QString &exec, const QByteArray &extra = {}) {
        write("applications/" + id + ".desktop", "[Desktop Entry]\nType=Application\nName=" + name.toUtf8()
                                                     + "\nExec=" + exec.toUtf8() + "\nIcon=" + id.toUtf8() + "\n" + extra);
    }

    // startedAt is in seconds of uptime; the fake clock stands at 1000.
    void process(qint64 pid, qint64 parent, int startedAt, const QString &exe, const QString &unit, long cpuTicks = 0) {
        const QString name = "proc/" + QString::number(pid);
        QDir(dir.path()).mkpath(name);
        const QByteArray comm = exe.section('/', -1).toUtf8();
        QByteArray stat = QByteArray::number(pid) + " (" + comm + ") S " + QByteArray::number(parent);
        for (int field = 5; field <= 21; ++field)
            stat += field == 14 ? " " + QByteArray::number(qlonglong(cpuTicks)) : QByteArray(" 0");
        stat += " " + QByteArray::number(qint64(startedAt) * sysconf(_SC_CLK_TCK)) + " 0 0\n";
        write(name + "/stat", stat);
        write(name + "/status", "Name:\tx\nRssAnon:\t  100000 kB\nRssFile:\t  5000 kB\nVmSwap:\t  23000 kB\n");
        write(name + "/cmdline", exe.toUtf8() + QByteArray(1, '\0'));
        write(name + "/cgroup", "0::/user.slice/user@1000.service/app.slice/" + unit.toUtf8() + "\n");
        QFile::link(exe, dir.filePath(name + "/exe"));
    }

    void windows(const QList<qint64> &pids) {
        QByteArray json = "[";
        for (const auto pid : pids)
            json += (json.size() > 1 ? "," : "") + QByteArray("{\"pid\":") + QByteArray::number(pid) + "}";
        write("clients.json", json + "]");
    }

    BackendOptions options() {
        BackendOptions options;
        options.procRoot = dir.filePath("proc");
        options.desktopDirectories = {dir.filePath("applications")};
        options.hyprctl = dir.filePath("hyprctl");
        options.configDirectory = dir.filePath("config");
        options.cacheDirectory = dir.filePath("cache");
        options.trayPids = [this] { return tray; };
        options.sendSignal = [this](qint64 pid, int signal) {
            signalsSent.append({pid, signal});
            return true;
        };
        options.resolveIcon = [](const QString &name) { return name; };
        options.poll = false;
        return options;
    }
};

class StreetCleanerTests : public QObject {
    Q_OBJECT

private slots:
    void appWithoutWindowIsLeftOver()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(101, 100, 101, "/opt/discord/Discord", "app-discord-100.scope");
        machine.tray = {100};

        Backend backend(machine.options());
        QCOMPARE(backend.problem(), QString());
        QCOMPARE(backend.leftovers().size(), 1);
        const auto row = backend.leftovers().first().toMap();
        QCOMPARE(row["name"].toString(), QString("Discord"));
        QCOMPARE(row["key"].toString(), QString("discord"));
        QCOMPARE(row["tray"].toBool(), true);
        QCOMPARE(row["minutes"].toInt(), 15);
        // Two processes of 100000 kB in RAM and 23000 kB in swap each.
        QCOMPARE(row["megabytes"].toInt(), 240);
    }

    void windowOfAHelperKeepsTheAppOffTheList()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(101, 100, 101, "/opt/discord/Discord", "app-discord-100.scope");
        machine.windows({101});

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 0);
        // And it is reported as an app with a window, by its unit.
        QCOMPARE(backend.windowed().size(), 1);
        QVERIFY(backend.windowed().first().endsWith("app-discord-100.scope"));
    }

    void appSplitOverTwoUnitsIsOneApp()
    {
        Machine machine;
        // Electron moves its main process to its own unit; the helpers stay
        // in the unit the launcher made.
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(101, 100, 101, "/opt/discord/Discord", "app-Hyprland-gtk\\x2dlaunch-9bd68474.scope");
        machine.process(102, 101, 102, "/opt/discord/Discord", "app-Hyprland-gtk\\x2dlaunch-9bd68474.scope");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 1);
        // Only the app itself is asked; it closes its own helpers.
        backend.quit(backend.leftovers().first().toMap()["unit"].toString());
        QCOMPARE(machine.signalsSent.size(), 1);
        QCOMPARE(machine.signalsSent.first().first, 100);

        machine.windows({102});
        backend.refresh();
        QCOMPARE(backend.leftovers().size(), 0);
    }

    void helperThatLeftItsParentStaysWithItsApp()
    {
        Machine machine;
        // An AppImage (Trezor Suite): the main process moves to its own
        // unit, and the file system it runs from stays in the launcher's
        // unit with no parent. Quitting that one takes the app down.
        machine.desktop("trezor-suite", "Trezor Suite", "/opt/Trezor-Suite.AppImage");
        machine.process(100, 1, 100, "/tmp/.mount_Trezor/trezor-suite", "app-trezor\\x2dsuite\\x2ddesktop-100.scope");
        machine.process(101, 1, 101, "/opt/Trezor-Suite.AppImage", "app-Hyprland-gtk\\x2dlaunch-9bd68474.scope");
        machine.process(102, 100, 102, "/tmp/.mount_Trezor/trezor-suite", "app-Hyprland-gtk\\x2dlaunch-9bd68474.scope");
        machine.process(103, 1, 103, "/tmp/.mount_Trezor/chrome_crashpad_handler", "app-Hyprland-gtk\\x2dlaunch-9bd68474.scope");
        machine.windows({100});

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 0);

        // Once the app is gone, what it left behind is a leftover again.
        machine.windows({});
        QDir(machine.dir.filePath("proc/100")).removeRecursively();
        QDir(machine.dir.filePath("proc/102")).removeRecursively();
        backend.refresh();
        QCOMPARE(backend.leftovers().size(), 1);
    }

    void panelCountsAsAWindow()
    {
        Machine machine;
        machine.process(100, 1, 100, "/usr/bin/notes", "app-notes-100.scope");
        machine.write("layers.json", R"({"DP-1":{"levels":{"2":[{"namespace":"notes","pid":100}]}}})");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 0);
    }

    void servicesAndUnknownProgramsAreLeftAlone()
    {
        Machine machine;
        // A service someone set up on purpose, and a program with no entry
        // in the launcher: neither is a closed app.
        machine.process(100, 1, 100, "/usr/bin/notes", "notes-sync.service");
        machine.process(200, 1, 100, "/usr/bin/udiskie", "app-graphical.slice/app-Hyprland-udiskie-5f7bed8c.scope");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 0);
    }

    void hiddenLauncherEntryIsNotAnApp()
    {
        Machine machine;
        machine.desktop("agent", "Agent", "agent", "NoDisplay=true\n");
        machine.process(100, 1, 100, "/usr/bin/agent", "app-agent-100.scope");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 0);
    }

    void appStillStartingIsNotLeftOver()
    {
        Machine machine;
        machine.process(100, 1, 997, "/usr/bin/notes", "app-notes-100.scope");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 0);
    }

    void appStartedOverDBusIsRecognised()
    {
        Machine machine;
        machine.process(100, 1, 100, "/usr/bin/Telegram",
                        "app-dbus\\x2d:1.1\\x2dorg.telegram.desktop.slice/dbus-:1.1-org.telegram.desktop@0.service");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 1);
        QCOMPARE(backend.leftovers().first().toMap()["name"].toString(), QString("Telegram"));
    }

    void knownAppWithoutLauncherEntryIsNamedFromTheCatalog()
    {
        Machine machine;
        // The unit is named after Chromium, as Electron apps do; the program
        // name decides.
        machine.process(100, 1, 100, "/usr/lib/chatgpt/ChatGPT", "app-org.chromium.Chromium-100.scope");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 1);
        QCOMPARE(backend.leftovers().first().toMap()["name"].toString(), QString("ChatGPT"));
    }

    void appStartedByAnotherAppIsItsOwnApp()
    {
        Machine machine;
        // Chromium opens a download with ChatGPT: ChatGPT is Chromium's
        // grandchild and its helpers stay in Chromium's unit, yet it is
        // not part of Chromium, whose window says nothing about it.
        machine.process(100, 1, 100, "/usr/lib/chromium/chromium", "app-org.chromium.Chromium-100.scope");
        machine.process(101, 100, 101, "/usr/lib/chromium/chromium", "app-org.chromium.Chromium-100.scope");
        machine.process(150, 100, 200, "/usr/bin/xdg-open", "app-org.chromium.Chromium-100.scope");
        machine.process(200, 150, 200, "/usr/lib/chatgpt/ChatGPT", "app-org.chromium.Chromium-200.scope");
        machine.process(201, 200, 201, "/usr/lib/chatgpt/ChatGPT", "app-org.chromium.Chromium-100.scope");
        machine.windows({100});

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().size(), 1);
        const auto row = backend.leftovers().first().toMap();
        QCOMPARE(row["name"].toString(), QString("ChatGPT"));
        QCOMPARE(row["megabytes"].toInt(), 240);
    }

    void quitAsksTheAppAndForceQuitKillsEveryProcess()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(101, 100, 101, "/opt/discord/Discord", "app-discord-100.scope");

        Backend backend(machine.options());
        const QString unit = backend.leftovers().first().toMap()["unit"].toString();
        backend.quit(unit);
        QCOMPARE(machine.signalsSent.size(), 1);
        QCOMPARE(machine.signalsSent.at(0).first, 100);
        QCOMPARE(machine.signalsSent.at(0).second, SIGTERM);
        QCOMPARE(backend.leftovers().first().toMap()["closing"].toBool(), true);

        backend.forceQuit(unit);
        QCOMPARE(machine.signalsSent.size(), 3);
        QCOMPARE(machine.signalsSent.at(2).second, SIGKILL);
    }

    void helpersLeftBehindAreAskedOnceTheAppIsGone()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(101, 100, 101, "/opt/discord/Discord", "app-discord-100.scope");

        Backend backend(machine.options());
        backend.quit(backend.leftovers().first().toMap()["unit"].toString());
        // The app is still closing: its helper is left in peace.
        QVERIFY(backend.finishQuits());
        QCOMPARE(machine.signalsSent.size(), 1);

        // The app has gone and the helper has not followed.
        QDir(machine.dir.filePath("proc/100")).removeRecursively();
        QVERIFY(!backend.finishQuits());
        QCOMPARE(machine.signalsSent.size(), 2);
        QCOMPARE(machine.signalsSent.last().first, 101);
        QCOMPARE(machine.signalsSent.last().second, SIGTERM);
    }

    void reusedProcessIdIsNotSignalled()
    {
        Machine machine;
        machine.process(100, 1, 100, "/usr/bin/notes", "app-notes-100.scope");

        Backend backend(machine.options());
        const QString unit = backend.leftovers().first().toMap()["unit"].toString();
        // The app went away and its number now belongs to something else.
        machine.process(100, 1, 990, "/usr/bin/other", "app-other-100.scope");
        backend.quit(unit);
        QCOMPARE(machine.signalsSent.size(), 0);
    }

    void allowedAppStaysThroughASweepAndARestart()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(200, 1, 100, "/usr/bin/notes", "app-notes-200.scope");

        {
            Backend backend(machine.options());
            QCOMPARE(backend.sweepable(), 2);
            backend.setAllowed("discord", true);
            QCOMPARE(backend.sweepable(), 1);
        }

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().last().toMap()["name"].toString(), QString("Discord"));
        QCOMPARE(backend.leftovers().last().toMap()["allowed"].toBool(), true);
        backend.sweep();
        QCOMPARE(machine.signalsSent.size(), 1);
        QCOMPARE(machine.signalsSent.first().first, 200);
    }

    void processorShareIsMeasuredBetweenTwoLooks()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");

        Backend backend(machine.options());
        QCOMPARE(backend.leftovers().first().toMap()["cpu"].toDouble(), -1.0);
        QCOMPARE(backend.system()["cpu"].toDouble(), -1.0);
        QCOMPARE(backend.system()["memoryTotalMb"].toInt(), 16000);
        QCOMPARE(backend.system()["memoryUsedMb"].toInt(), 8000);
        QCOMPARE(backend.system()["cores"].toInt(), 4);

        // Half a second of processor time later, of one for the whole machine.
        QTest::qWait(250);
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope", sysconf(_SC_CLK_TCK) / 2);
        machine.cpu(1);
        backend.refresh();
        const auto row = backend.leftovers().first().toMap();
        QCOMPARE(row["cpuSeconds"].toDouble(), 0.5);
        // About 0.25 s passed on four cores: the app took up to half of them.
        const double share = row["cpu"].toDouble();
        QVERIFY2(share > 25 && share <= 50, qPrintable(row["cpu"].toString()));
        // The machine as a whole worked twice as much as the app.
        QVERIFY(qAbs(backend.system()["cpu"].toDouble() - qMin(100.0, share * 2)) < 0.3);
        QVERIFY(backend.known().first().toMap()["cpu"].toDouble() > 25);
        QCOMPARE(backend.known().first().toMap()["megabytes"].toInt(), 120);
    }

    void launcherEntriesComeFromTheCacheUntilAFolderChanges()
    {
        Machine machine;
        machine.process(100, 1, 100, "/usr/bin/notes", "app-notes-100.scope");
        { Backend first(machine.options()); QCOMPARE(first.leftovers().size(), 1); }
        QVERIFY(QFile::exists(machine.dir.filePath("cache/launcher.json")));

        // The cache answers: a rewritten cache file shows up in the list.
        QFile cache(machine.dir.filePath("cache/launcher.json"));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        QByteArray text = cache.readAll();
        cache.close();
        machine.write("cache/launcher.json", text.replace("\"Notes\"", "\"Cached\""));
        { Backend second(machine.options()); QCOMPARE(second.leftovers().first().toMap()["name"].toString(), QString("Cached")); }

        // A new entry changes the folder, and the files are read again.
        QTest::qWait(20);
        machine.desktop("other", "Other", "other");
        Backend third(machine.options());
        QCOMPARE(third.leftovers().first().toMap()["name"].toString(), QString("Notes"));
    }

    void backgroundSettingIsOnUntilTurnedOffAndIsKept()
    {
        Machine machine;
        {
            Backend backend(machine.options());
            QCOMPARE(backend.background(), true);
            QCOMPARE(backend.autokill(), false);
            backend.setBackground(false);
            backend.setAutokill(true);
        }
        Backend backend(machine.options());
        QCOMPARE(backend.background(), false);
        QCOMPARE(backend.autokill(), true);
        // One setting does not wipe the other.
        backend.setBackground(true);
        QCOMPARE(Backend(machine.options()).autokill(), true);
        QVERIFY(machine.dir.filePath("config/settings.json").size() > 0);
    }

    void openStartsTheAppFromItsLauncherEntry()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(200, 1, 100, "/usr/lib/chatgpt/ChatGPT", "app-org.chromium.Chromium-200.scope");
        QStringList launched;
        auto options = machine.options();
        options.launch = [&](const QString &id) { launched.append(id); return true; };

        Backend backend(options);
        QHash<QString, QString> desktop;
        for (const auto &row : backend.leftovers())
            desktop.insert(row.toMap()["name"].toString(), row.toMap()["desktop"].toString());
        QCOMPARE(desktop.value("Discord"), QString("discord"));
        // Known from the catalog only: nothing to open it with.
        QCOMPARE(desktop.value("ChatGPT"), QString());

        QVERIFY(backend.open("discord"));
        QVERIFY(!backend.open(""));
        QCOMPARE(launched, QStringList{"discord"});
    }

    void knownAppsShowTheirState()
    {
        Machine machine;
        machine.desktop("slack", "Slack", "slack");
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.process(200, 1, 100, "/usr/bin/Telegram", "app-telegram-200.scope");
        machine.windows({200});

        Backend backend(machine.options());
        QHash<QString, QString> states;
        for (const auto &row : backend.known())
            states.insert(row.toMap()["name"].toString(), row.toMap()["state"].toString());
        QCOMPARE(states.value("Discord"), QString("background"));
        QCOMPARE(states.value("Telegram"), QString("open"));
        QCOMPARE(states.value("Slack"), QString("stopped"));
        QCOMPARE(states.value("Steam"), QString("absent"));
        QCOMPARE(backend.known().first().toMap()["name"].toString(), QString("Discord"));
    }

    void silentHyprlandIsReportedAndNothingIsListed()
    {
        Machine machine;
        machine.process(100, 1, 100, "/opt/discord/Discord", "app-discord-100.scope");
        machine.write("hyprctl", "#!/bin/sh\nexit 1\n");

        Backend backend(machine.options());
        QCOMPARE(backend.problem(), QString("hyprland"));
        QCOMPARE(backend.leftovers().size(), 0);
    }

    void scriptIsNamedByItsFileNotItsInterpreter()
    {
        ProcessInfo process;
        process.exe = "/usr/bin/python3.13";
        process.comm = "python3";
        process.argv = {"/usr/bin/python3", "-u", "/usr/bin/solaar"};
        QVERIFY(Scanner::processKeys(process).contains("solaar"));
        QCOMPARE(Scanner::unitKey("/app.slice/app-Hyprland-xdg\\x2dterminal\\x2dexec-54ca5ecf.scope"),
                 QString("xdg-terminal-exec"));
    }

    void everyCatalogEntryIsComplete()
    {
        const auto catalog = Scanner::loadCatalog(":/catalog.json");
        QVERIFY(catalog.size() > 50);
        QSet<QString> ids;
        for (const auto &entry : catalog) {
            QVERIFY2(!ids.contains(entry.id), qPrintable(entry.id));
            ids.insert(entry.id);
            QVERIFY2(!entry.name.isEmpty() && !entry.match.isEmpty(), qPrintable(entry.id));
            QVERIFY2(QStringList({"tray", "setting", "helper", "background"}).contains(entry.habit), qPrintable(entry.id));
        }
    }

    void russianCatalogCoversEveryString()
    {
        // Every qsTr() string in the QML must have a Russian translation.
        QStringList sources;
        for (const auto &name : {":/Main.qml", ":/AppRow.qml"}) {
            QFile file(name);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QString text = QString::fromUtf8(file.readAll());
            static const QRegularExpression call("qsTr\\(\"((?:[^\"\\\\]|\\\\.)*)\"\\)");
            for (auto it = call.globalMatch(text); it.hasNext();)
                sources.append(it.next().captured(1));
        }
        QVERIFY(sources.size() > 20);
        QFile catalog(":/i18n/ru.json");
        QVERIFY(catalog.open(QIODevice::ReadOnly));
        const QJsonObject russian = QJsonDocument::fromJson(catalog.readAll()).object();
        for (const auto &source : sources)
            QVERIFY2(!russian.value(source).toString().isEmpty(), qPrintable(source));
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
        QCOMPARE(theme.dark(), true);
    }

    void themeReadsTheBarFontSize()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QCOMPARE(Theme(dir.path()).fontSize(), 12);

        QFile theme(dir.path() + "/theme/shell.toml");
        QVERIFY(theme.open(QIODevice::WriteOnly));
        theme.write("[bar]\nbase-size = 40\n\n[font]  # sizes\nbase-size = 14\n");
        theme.close();
        QCOMPARE(Theme(dir.path()).fontSize(), 14);

        // The user's own setting wins over the theme's.
        QFile own(dir.path() + "/shell.toml");
        QVERIFY(own.open(QIODevice::WriteOnly));
        own.write("[font]\nbase-size = 11 # as the terminal\n");
        own.close();
        QCOMPARE(Theme(dir.path()).fontSize(), 11);
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#112233\"\nbackground = \"#fafafa\"\nforeground = \"#101010\"\nred = \"#aa0000\"\n");
        colors.close();

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
        // The window takes the theme's own background and text, light or dark.
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#101010"));
        QCOMPARE(theme.urgent(), QColor("#aa0000"));
        QCOMPARE(theme.dark(), false);
        QVERIFY(theme.dim().lightnessF() > theme.foreground().lightnessF());
        QVERIFY(theme.dim().lightnessF() < theme.background().lightnessF());
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorFollowsTheLanguageFile()
    {
        QTemporaryDir dir;
        QFile language(dir.path() + "/language");
        QVERIFY(language.open(QIODevice::WriteOnly));
        language.write("ru\n");
        language.close();

        Translator translator(dir.path() + "/language", ":/i18n");
        QCOMPARE(translator.language(), QString("ru"));
        QCOMPARE(translator.translate("Main", "Quit"), QString("Закрыть"));
    }
};

QTEST_MAIN(StreetCleanerTests)
#include "street-cleaner_tests.moc"
