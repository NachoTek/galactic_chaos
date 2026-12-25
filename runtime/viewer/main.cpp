// runtime/viewer/main.cpp — entry point for galactic-chaos-viewer.
//
// A plain QGuiApplication + QQmlApplicationEngine. The UI (viewer.qml) is QML
// over the SHIPPED composition's components, imported from the source package
// by relative directory import; ViewerWorld (the in-process engine: virtual
// Arrangement, World, 30 Hz publishes) is exposed as the `viewerWorld` context
// property. No D-Bus, no Plasma session: see runtime/viewer/README.md.
//
// usage: galactic-chaos-viewer [--layout FILE] [--seed N] [--qml FILE]
//        galactic-chaos-viewer --single-window [--seed N] [--qml FILE]
#include "core/visualscene.h"
#include "render/densestarfield.h"
#include "viewerworld.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QScreen>
#include <QUrl>

#include <cstdio>

#ifndef GC_VIEWER_QML
#define GC_VIEWER_QML "viewer.qml"
#endif
#ifndef GC_VIEWER_SINGLEWINDOW_QML
#define GC_VIEWER_SINGLEWINDOW_QML "singlewindow.qml"
#endif

// --layout accepts a real path (relative or absolute) or a bare layout name.
// A bare name resolves against the user's saved-layouts dir first, then the
// committed examples next to viewer.qml in the source tree.
static QString resolveLayoutArg(const QString &arg, const ViewerWorld &world,
                                const QString &qmlPath)
{
    if (QFileInfo::exists(arg) || arg.contains(QLatin1Char('/')))
        return arg;
    const QString base = arg.endsWith(QLatin1String(".json"))
        ? arg
        : arg + QStringLiteral(".json");
    const QStringList candidates = {
        world.layoutDir() + QLatin1Char('/') + base,
        QFileInfo(qmlPath).absolutePath() + QStringLiteral("/layouts/") + base
    };
    for (const QString &candidate : candidates)
        if (QFileInfo::exists(candidate))
            return candidate;
    return arg;
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("nachotek"));
    QGuiApplication::setApplicationName(QStringLiteral("galactic-chaos-viewer"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Galactic Chaos virtual-desktop viewer: the shipped "
                       "wallpaper composition, N simulated monitors, no "
                       "Plasma session; --single-window hosts one View of the "
                       "running default World in one window."));
    parser.addHelpOption();
    const QCommandLineOption layoutOption(
        QStringLiteral("layout"),
        QStringLiteral("Load a layout on start: a JSON file path, or a bare "
                       "name resolved against your saved layouts and the "
                       "committed examples in runtime/viewer/layouts/. "
                       "Rejected together with --single-window."),
        QStringLiteral("name-or-file"));
    const QCommandLineOption singleWindowOption(
        QStringLiteral("single-window"),
        QStringLiteral("Open one native resizable window showing one View of "
                       "the running default 1920x1080 World (no Arrangement "
                       "UI; cannot be combined with --layout)."));
    const QCommandLineOption seedOption(QStringLiteral("seed"),
                                        QStringLiteral("World seed (default 24301)."),
                                        QStringLiteral("n"));
    const QCommandLineOption qmlOption(QStringLiteral("qml"),
                                       QStringLiteral("Viewer QML override."),
                                       QStringLiteral("file"));
    const QCommandLineOption densityOption(QStringLiteral("density"),
        QStringLiteral("Prototype Star density multiplier (0 uses the baseline)."),
        QStringLiteral("0-1200"), QString::number(galactic::kDefaultVisualDensity));
    const QCommandLineOption sceneOption(QStringLiteral("scene"),
        QStringLiteral("Prototype scene: survey, passage, merger, starburst, or starburst-poor."),
        QStringLiteral("name"), QStringLiteral("survey"));
    const QCommandLineOption qualityOption(QStringLiteral("quality"),
        QStringLiteral("Prototype quality (0 full, 1 balanced, 2 low, -1 adaptive)."),
        QStringLiteral("level"), QStringLiteral("0"));
    parser.addOptions({layoutOption, singleWindowOption, seedOption, qmlOption,
                       densityOption, sceneOption, qualityOption});
    parser.process(app);

    const bool singleWindow = parser.isSet(singleWindowOption);
    if (singleWindow && parser.isSet(layoutOption)) {
        std::fprintf(stderr, "viewer: --layout cannot be combined with --single-window\n");
        return 2;
    }

    const QString qmlPath = parser.isSet(qmlOption)
        ? parser.value(qmlOption)
        : (singleWindow ? QStringLiteral(GC_VIEWER_SINGLEWINDOW_QML)
                        : QStringLiteral(GC_VIEWER_QML));

    ViewerWorld world(singleWindow ? ViewerWorld::Mode::SingleWindow
                                  : ViewerWorld::Mode::Arrangement);
    if (parser.isSet(layoutOption)) {
        const QString layoutArg = parser.value(layoutOption);
        const QString error = world.loadLayout(resolveLayoutArg(layoutArg, world, qmlPath));
        if (!error.isEmpty()) {
            std::fprintf(stderr, "viewer: %s\n", qPrintable(error));
            if (!layoutArg.contains(QLatin1Char('/')))
                std::fprintf(stderr,
                             "viewer: --layout '%s' matched neither a path, a saved "
                             "layout (%s) nor a committed example (%s/layouts)\n",
                             qPrintable(layoutArg), qPrintable(world.layoutDir()),
                             qPrintable(QFileInfo(qmlPath).absolutePath()));
            return 2;
        }
    }
    if (parser.isSet(seedOption)) {
        bool ok = false;
        const quint64 seed = parser.value(seedOption).toULongLong(&ok);
        if (!ok) {
            std::fprintf(stderr, "viewer: --seed needs an integer\n");
            return 2;
        }
        world.setSeed(seed);
    }

    bool validDensity = false;
    const int density = parser.value(densityOption).toInt(&validDensity);
    bool validQuality = false;
    const int quality = parser.value(qualityOption).toInt(&validQuality);
    galactic::VisualScene scene;
    if (!validQuality || quality < -1 || quality > 2 || !validDensity || density < 0 || density > galactic::kMaxVisualDensity
        || !galactic::parseVisualScene(parser.value(sceneOption).toStdString(), scene)
        || (density == 0 && scene != galactic::VisualScene::Survey)) {
        std::fprintf(stderr, "viewer: choose a valid prototype scene, density, and quality\n");
        return 2;
    }
    world.setVisualScene(scene, density);

    qmlRegisterType<DenseStarField>("GalacticChaos.Viewer", 1, 0, "DenseStarField");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("viewerWorld"), &world);
    engine.rootContext()->setContextProperty(QStringLiteral("viewerQuality"),
        density > 0 || parser.isSet(qualityOption) ? quality : -1);
    if (singleWindow && app.primaryScreen()) {
        engine.rootContext()->setContextProperty(QStringLiteral("viewerWorkArea"),
            app.primaryScreen()->availableGeometry().size());
    }
    engine.load(QUrl::fromLocalFile(qmlPath));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "viewer: failed to load %s\n", qPrintable(qmlPath));
        return 1;
    }
    return app.exec();
}
