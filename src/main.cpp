// street-cleaner: lists the apps that kept running after their window was
// closed, and quits them.

#include <QCoreApplication>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickStyle>
#include <QTextStream>
#include <QUrl>

#include "backend.h"
#include "theme.h"
#include "translator.h"

// Hands the launcher's own icons to QML, so each app looks as it does in
// the app list.
class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Pixmap) {}

    QPixmap requestPixmap(const QString &id, QSize *size, const QSize &requested) override {
        const int side = requested.width() > 0 ? requested.width() : 64;
        const QPixmap pixmap = QIcon::fromTheme(id).pixmap(side, side);
        if (size)
            *size = pixmap.size();
        return pixmap;
    }
};

// The commands that need no window: the bar panel runs on them, and so can
// a script. Each prints to stdout, and exits 1 with the reason on stderr.
static const QStringList commands{"list", "quit", "force", "sweep", "allow", "disallow"};

static int command(const QStringList &arguments) {
    QTextStream out(stdout), err(stderr);
    BackendOptions options;
    options.poll = false;
    // Callers get the launcher's icon name and look the picture up themselves.
    options.resolveIcon = [](const QString &name) { return name; };
    Backend backend(options);

    const QString verb = arguments.value(1), target = arguments.value(2);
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
        if (verb == "quit")
            backend.quit(target);
        else
            backend.forceQuit(target);
        return 0;
    }
    if (verb == "sweep") {
        backend.sweep();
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

    QGuiApplication app(argc, argv);
    app.setApplicationName("street-cleaner");
    app.setApplicationVersion("0.1.0");

    // App icons live in the hicolor theme and in the pixmaps folder; without
    // a desktop environment Qt is not told about either.
    if (QIcon::themeName().isEmpty() || QIcon::themeName() == "hicolor")
        QIcon::setThemeName("hicolor");
    QIcon::setFallbackThemeName("hicolor");
    QIcon::setFallbackSearchPaths(QIcon::fallbackSearchPaths() << "/usr/share/pixmaps");

    // Matches the window to street-cleaner.desktop, so the compositor
    // (Wayland app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("street-cleaner");
    app.setWindowIcon(QIcon::fromTheme("street-cleaner"));

    QQuickStyle::setStyle("Material");

    // The font picked under Omarchy's Style > Font is the system's monospace
    // font, the one the bar and its panels are set in.
    QFont font = app.font();
    font.setFamily(QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
    app.setFont(font);

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    engine.addImageProvider("appicon", new IconProvider);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
