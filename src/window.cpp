// street-cleaner-window: the window that lists the apps that kept running
// after their window was closed, and quits them. Started by street-cleaner.

#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickStyle>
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

int main(int argc, char *argv[]) {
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
    BackendOptions options;
    options.resolveIcon = [](const QString &name) {
        if (name.isEmpty())
            return QString();
        if (name.startsWith('/'))
            return QFile::exists(name) ? "file://" + name : QString();
        return QIcon::hasThemeIcon(name) ? "image://appicon/" + name : QString();
    };
    Backend backend(options);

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
