// street-cleaner: the commands, and the door to the window.
//
// This program is what the bar panel runs at every look, so it is kept
// small: it links none of the window's libraries and starts in a fraction of
// the time. With no command it hands over to street-cleaner-window.

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <unistd.h>

#include "backend.h"

// The commands that need no window: the bar panel runs on them, and so can
// a script. Each prints to stdout, and exits 1 with the reason on stderr.
static const QStringList commands{"list", "quit", "force", "sweep", "allow", "disallow", "background", "autokill", "open"};

// Gives the apps a few seconds to go, then asks the helpers they left behind
// to quit as well. An app that is still there after that is left alone:
// force quit is the next step, and it is the caller's to take.
static void waitForQuits(Backend &backend) {
    for (int tries = 0; tries < 20 && backend.finishQuits(); ++tries)
        usleep(200000);
}

static int command(const QStringList &arguments) {
    QTextStream out(stdout), err(stderr);
    BackendOptions options;
    options.poll = false;
    // Callers get the launcher's icon name and look the picture up themselves.
    options.resolveIcon = [](const QString &name) { return name; };
    Backend backend(options);

    const QString verb = arguments.value(1), target = arguments.value(2);
    if (verb == "background" || verb == "autokill") {
        const bool isBackground = verb == "background";
        if (target == "on" || target == "off") {
            if (isBackground)
                backend.setBackground(target == "on");
            else
                backend.setAutokill(target == "on");
        } else if (!target.isEmpty()) {
            err << "street-cleaner: " << verb << " takes on or off\n";
            return 1;
        }
        out << ((isBackground ? backend.background() : backend.autokill()) ? "on" : "off") << '\n';
        return 0;
    }
    if (verb == "open") {
        if (target.isEmpty() || !backend.open(target)) {
            err << "street-cleaner: open needs a launcher entry name, the `desktop` value from `street-cleaner list --json`\n";
            return 1;
        }
        return 0;
    }
    if (verb != "list" && verb != "sweep" && target.isEmpty()) {
        err << "street-cleaner: " << verb << " needs " << (verb.endsWith("allow") ? "an app key" : "a unit") << " from `street-cleaner list --json`\n";
        return 1;
    }
    if (verb != "list" && verb != "allow" && verb != "disallow" && !backend.problem().isEmpty()) {
        err << "street-cleaner: Hyprland is not answering, so open windows cannot be told from closed ones\n";
        return 1;
    }
    if (verb == "quit" || verb == "force") {
        bool listed = false;
        for (const auto &row : backend.leftovers())
            listed = listed || row.toMap().value("unit").toString() == target;
        if (!listed) {
            err << "street-cleaner: no app without a window has the unit " << target << "\n";
            return 1;
        }
        if (verb == "quit") {
            backend.quit(target);
            waitForQuits(backend);
        } else {
            backend.forceQuit(target);
        }
        return 0;
    }
    if (verb == "sweep") {
        backend.sweep();
        waitForQuits(backend);
        return 0;
    }
    if (verb == "allow" || verb == "disallow") {
        backend.setAllowed(target, verb == "allow");
        return 0;
    }

    if (arguments.contains("--json")) {
        QJsonObject report;
        report["problem"] = backend.problem();
        report["leftovers"] = QJsonArray::fromVariantList(backend.leftovers());
        report["known"] = QJsonArray::fromVariantList(backend.known());
        report["system"] = QJsonObject::fromVariantMap(backend.system());
        report["windowed"] = QJsonArray::fromStringList(backend.windowed());
        out << QJsonDocument(report).toJson(QJsonDocument::Compact) << '\n';
        return 0;
    }
    if (!backend.problem().isEmpty()) {
        err << "street-cleaner: Hyprland is not answering, so open windows cannot be told from closed ones\n";
        return 1;
    }
    for (const auto &row : backend.leftovers()) {
        const auto map = row.toMap();
        out << map["name"].toString() << '\t' << map["megabytes"].toInt() << " MB\t" << map["minutes"].toInt()
            << " min" << (map["tray"].toBool() ? "\ttray" : "") << (map["allowed"].toBool() ? "\tallowed" : "") << '\n';
    }
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc > 1 && commands.contains(QString::fromLocal8Bit(argv[1]))) {
        QCoreApplication app(argc, argv);
        return command(app.arguments());
    }

    // The window lives beside this program, wherever the two were installed.
    const QByteArray window =
        QFileInfo(QFileInfo("/proc/self/exe").canonicalFilePath()).absolutePath().toLocal8Bit() + "/street-cleaner-window";
    argv[0] = const_cast<char *>(window.constData());
    execv(window.constData(), argv);
    QTextStream(stderr) << "street-cleaner: could not start " << window << "\n";
    return 1;
}
