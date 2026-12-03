// street-cleaner: lists the apps that kept running after their window was
// closed, and quits them.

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

// `street-cleaner list [--json]` prints the leftovers and needs no display.
static int list(bool json) {
    BackendOptions options;
    options.poll = false;
    Backend backend(options);
    QTextStream out(stdout), err(stderr);
    if (!backend.problem().isEmpty()) {
        err << "street-cleaner: Hyprland is not answering, so open windows cannot be told from closed ones\n";
        return 1;
    }
    if (json) {
        QJsonArray rows;
        for (const auto &row : backend.leftovers()) {
            QJsonObject object = QJsonObject::fromVariantMap(row.toMap());
            object.remove("icon");
            object.remove("closing");
            object.remove("stubborn");
            rows.append(object);
        }
        out << QJsonDocument(rows).toJson();
        return 0;
    }
    for (const auto &row : backend.leftovers()) {
        const auto map = row.toMap();
        out << map["name"].toString() << '\t' << map["megabytes"].toInt() << " MB\t" << map["minutes"].toInt()
            << " min" << (map["tray"].toBool() ? "\ttray" : "") << (map["allowed"].toBool() ? "\tallowed" : "") << '\n';
    }
    return 0;
}

int main(int argc, char *argv[]) {
    const bool listing = argc > 1 && QByteArray(argv[1]) == "list";
    if (listing)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("street-cleaner");
    app.setApplicationVersion("0.1.0");

    // App icons live in the hicolor theme and in the pixmaps folder; without
    // a desktop environment Qt is not told about either.
    if (QIcon::themeName().isEmpty() || QIcon::themeName() == "hicolor")
        QIcon::setThemeName("hicolor");
    QIcon::setFallbackThemeName("hicolor");
    QIcon::setFallbackSearchPaths(QIcon::fallbackSearchPaths() << "/usr/share/pixmaps");

    if (listing)
        return list(app.arguments().contains("--json"));

    // Matches the window to street-cleaner.desktop, so the compositor
    // (Wayland app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("street-cleaner");
    app.setWindowIcon(QIcon::fromTheme("street-cleaner"));

    QQuickStyle::setStyle("Material");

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
