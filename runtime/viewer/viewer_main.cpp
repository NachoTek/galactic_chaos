// runtime/viewer/viewer_main.cpp — galactic-chaos-viewer application.
//
// A plain QGuiApplication + QQmlApplicationEngine. The UI (viewer.qml) is QML
// over the SHIPPED composition's components, imported from the source package
// by relative directory import; ViewerWorld (the in-process engine: virtual
// Arrangement, World, 30 Hz publishes) is exposed as the `viewerWorld` context
// property. No D-Bus, no Plasma session: see runtime/viewer/README.md.
//
// usage: galactic-chaos-viewer [--seed N] [--scene NAME] [--density N] [--qml FILE]
//        galactic-chaos-viewer --layout FILE [--seed N] [--qml FILE]
//        galactic-chaos-viewer --single-window [--seed N] [--scene NAME]
//                              [--density N] [--qml FILE]
//        add --record-routine-star-events to record routine Star life-cycle
//        events in the event log and Timeline (off by default).
//
// With neither --single-window nor --layout (and no --qml test override) the
// Viewer opens the startup chooser prefilled with the supplied run settings.
#include "core/visualscene.h"
#include "render/densestarfield.h"
#include "render/nebulatexture.h"
#include "viewer_capture.h"
#include "viewerworld.h"
#include "viewer_main.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QScreen>
#include <QSize>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <cstdio>
#include <functional>

#ifndef GC_VIEWER_QML
#define GC_VIEWER_QML "viewer.qml"
#endif
#ifndef GC_VIEWER_SINGLEWINDOW_QML
#define GC_VIEWER_SINGLEWINDOW_QML "singlewindow.qml"
#endif
#ifndef GC_VIEWER_CHOOSER_QML
#define GC_VIEWER_CHOOSER_QML "chooser.qml"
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

// The chooser's C++ boundary: validate the selected settings, create the
// mode's ViewerWorld, and replace the chooser root with the mode window.
// The session chooses one mode at launch; the chooser is shown only once.
class ViewerLauncher : public QObject
{
    Q_OBJECT
public:
    ViewerLauncher(QQmlApplicationEngine *engine, const QString &arrangementQml,
                   const QString &singleWindowQml, const QSize &workArea,
                   bool qualityExplicit, bool recordRoutineStarEvents,
                   QObject *parent = nullptr)
        : QObject(parent)
        , engine_(engine)
        , arrangementQml_(arrangementQml)
        , singleWindowQml_(singleWindowQml)
        , workArea_(workArea)
        , qualityExplicit_(qualityExplicit)
        , recordRoutineStarEvents_(recordRoutineStarEvents)
    {
    }

    Q_INVOKABLE QString launch(const QString &modeName, const QString &seedText,
                               const QString &sceneName, int density, int quality)
    {
        const QString trimmedSeed = seedText.trimmed();
        const bool decimal = !trimmedSeed.isEmpty()
            && std::all_of(trimmedSeed.cbegin(), trimmedSeed.cend(), [](QChar ch) {
                   return ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
               });
        bool seedOk = false;
        const quint64 seed = decimal ? trimmedSeed.toULongLong(&seedOk, 10) : 0;
        if (!decimal || !seedOk)
            return QStringLiteral("Enter a decimal seed (0-18446744073709551615)");

        galactic::VisualScene scene;
        if (!galactic::parseVisualScene(sceneName.toStdString(), scene)
            || density < 0 || density > galactic::kMaxVisualDensity
            || (density == 0 && scene != galactic::VisualScene::Survey)
            || quality < -1 || quality > 2)
            return QStringLiteral("Choose a valid prototype scene, density, and quality");

        ViewerWorld::Mode worldMode;
        QString qmlPath;
        if (modeName == QLatin1String("single-window")) {
            worldMode = ViewerWorld::Mode::SingleWindow;
            qmlPath = singleWindowQml_;
        } else if (modeName == QLatin1String("arrangement")) {
            worldMode = ViewerWorld::Mode::Arrangement;
            qmlPath = arrangementQml_;
        } else {
            return QStringLiteral("Choose Arrangement or Single-window mode");
        }

        auto *world = new ViewerWorld(worldMode, engine_);
        world->setRecordRoutineStarEvents(recordRoutineStarEvents_);
        world->setSeed(seed);
        world->setVisualScene(scene, density);
        const int effectiveQuality = density > 0 || qualityExplicit_ ? quality : -1;
        if (!loadRoot(world, qmlPath, effectiveQuality,
                      worldMode == ViewerWorld::Mode::SingleWindow)) {
            world->deleteLater();
            return QStringLiteral("Failed to load %1").arg(qmlPath);
        }
        return QString();
    }

private:
    bool loadRoot(ViewerWorld *world, const QString &qmlPath, int quality,
                  bool singleWindow)
    {
        const QList<QObject *> oldRoots = engine_->rootObjects();
        const int oldCount = oldRoots.size();
        engine_->rootContext()->setContextProperty(QStringLiteral("viewerWorld"), world);
        engine_->rootContext()->setContextProperty(QStringLiteral("viewerQuality"), quality);
        if (singleWindow && workArea_.isValid()) {
            engine_->rootContext()->setContextProperty(QStringLiteral("viewerWorkArea"),
                                                       workArea_);
        }
        engine_->load(QUrl::fromLocalFile(qmlPath));
        if (engine_->rootObjects().size() <= oldCount)
            return false;
        for (QObject *root : oldRoots) {
            if (!root)
                continue;
            root->setProperty("visible", false);
            root->deleteLater();
        }
        return true;
    }

    QQmlApplicationEngine *engine_ = nullptr;
    QString arrangementQml_;
    QString singleWindowQml_;
    QSize workArea_;
    bool qualityExplicit_ = false;
    bool recordRoutineStarEvents_ = false;
};

int runViewerApplication(int argc, char *argv[],
                         const std::function<void()> &afterLoad)
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("nachotek"));
    QGuiApplication::setApplicationName(QStringLiteral("galactic-chaos-viewer"));
    qmlRegisterType<DenseStarField>("GalacticChaos.Viewer", 1, 0, "DenseStarField");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Galactic Chaos virtual-desktop viewer: the shipped "
                       "wallpaper composition, N simulated monitors, no "
                       "Plasma session; --single-window hosts one View of the "
                       "running default World in one window. With no mode "
                       "flag a startup chooser opens prefilled with supplied "
                       "settings."));
    parser.addHelpOption();
    const QCommandLineOption layoutOption(
        QStringLiteral("layout"),
        QStringLiteral("Load a layout on start: a JSON file path, or a bare "
                       "name resolved against your saved layouts and the "
                       "committed examples in runtime/viewer/layouts/. Selects "
                       "Arrangement mode directly. Rejected together with "
                       "--single-window."),
        QStringLiteral("name-or-file"));
    const QCommandLineOption singleWindowOption(
        QStringLiteral("single-window"),
        QStringLiteral("Open one native resizable window showing one View of "
                       "the running default 1920x1080 World (no Arrangement "
                       "UI; selects Single-window mode directly and cannot be "
                       "combined with --layout)."));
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
        QStringLiteral("Scene: survey (the only scene; legacy scripted presets are retired)."),
        QStringLiteral("name"), QStringLiteral("survey"));
    const QCommandLineOption qualityOption(QStringLiteral("quality"),
        QStringLiteral("Prototype quality (0 full, 1 balanced, 2 low, -1 adaptive)."),
        QStringLiteral("level"), QStringLiteral("0"));
    const QCommandLineOption recordRoutineStarEventsOption(
        QStringLiteral("record-routine-star-events"),
        QStringLiteral("Record routine individual Star formation, capture, fling "
                       "and consumption events (default off to reduce load). "
                       "Does not change physics, statistics or orbits."));
    parser.addOptions({layoutOption, singleWindowOption, seedOption, qmlOption,
                       densityOption, sceneOption, qualityOption,
                       recordRoutineStarEventsOption});
    parser.process(app);

    const bool singleWindowFlag = parser.isSet(singleWindowOption);
    const bool layoutFlag = parser.isSet(layoutOption);
    const bool qmlFlag = parser.isSet(qmlOption);
    const bool recordRoutineStarEvents =
        parser.isSet(recordRoutineStarEventsOption);
    if (singleWindowFlag && layoutFlag) {
        std::fprintf(stderr, "viewer: --layout cannot be combined with --single-window\n");
        return 2;
    }

    QString seedText = QStringLiteral("24301");
    quint64 seed = 24301;
    if (parser.isSet(seedOption)) {
        seedText = parser.value(seedOption);
        bool ok = false;
        seed = seedText.toULongLong(&ok);
        if (!ok) {
            std::fprintf(stderr, "viewer: --seed needs an integer\n");
            return 2;
        }
    }

    const QString densityText = parser.value(densityOption);
    bool validDensity = false;
    const int density = densityText.toInt(&validDensity);
    const QString sceneText = parser.value(sceneOption);
    bool validQuality = false;
    const int quality = parser.value(qualityOption).toInt(&validQuality);
    galactic::VisualScene scene;
    if (!validQuality || quality < -1 || quality > 2 || !validDensity
        || density < 0 || density > galactic::kMaxVisualDensity
        || !galactic::parseVisualScene(sceneText.toStdString(), scene)
        || (density == 0 && scene != galactic::VisualScene::Survey)) {
        std::fprintf(stderr, "viewer: choose a valid prototype scene, density, and quality\n");
        return 2;
    }
    const bool qualityExplicit = parser.isSet(qualityOption);
    const QString qmlOverride = qmlFlag ? parser.value(qmlOption) : QString();
    const QString arrangementQml = QStringLiteral(GC_VIEWER_QML);
    const QString singleWindowQml = QStringLiteral(GC_VIEWER_SINGLEWINDOW_QML);
    const QSize workArea = app.primaryScreen()
        ? app.primaryScreen()->availableGeometry().size()
        : QSize();
    ViewerCapture capture;

    // No mode is implied: open the chooser. --qml remains a developer-only
    // direct Arrangement override so scripted QML probes keep working.
    if (!singleWindowFlag && !layoutFlag && !qmlFlag) {
        QVariantMap initial;
        initial.insert(QStringLiteral("mode"), QStringLiteral("arrangement"));
        initial.insert(QStringLiteral("seed"), seedText);
        initial.insert(QStringLiteral("scene"), sceneText);
        initial.insert(QStringLiteral("density"), densityText);
        initial.insert(QStringLiteral("quality"), quality);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("galacticchaos-nebula"),
                                new gc::NebulaTextureProvider);
        ViewerLauncher launcher(&engine, arrangementQml, singleWindowQml,
                                workArea, qualityExplicit,
                                recordRoutineStarEvents);
        engine.rootContext()->setContextProperty(QStringLiteral("viewerInitialOptions"),
                                                 initial);
        engine.rootContext()->setContextProperty(QStringLiteral("viewerLauncher"),
                                                 &launcher);
        engine.rootContext()->setContextProperty(QStringLiteral("viewerCapture"),
                                                 &capture);
        if (workArea.isValid()) {
            engine.rootContext()->setContextProperty(QStringLiteral("viewerWorkArea"),
                                                     workArea);
        }
        engine.load(QUrl::fromLocalFile(QStringLiteral(GC_VIEWER_CHOOSER_QML)));
        if (engine.rootObjects().isEmpty()) {
            std::fprintf(stderr, "viewer: failed to load %s\n", GC_VIEWER_CHOOSER_QML);
            return 1;
        }
        if (afterLoad)
            afterLoad();
        return app.exec();
    }

    const bool singleWindow = singleWindowFlag;
    const QString qmlPath = qmlFlag
        ? qmlOverride
        : (singleWindow ? singleWindowQml : arrangementQml);

    ViewerWorld world(singleWindow ? ViewerWorld::Mode::SingleWindow
                                   : ViewerWorld::Mode::Arrangement);
    world.setRecordRoutineStarEvents(recordRoutineStarEvents);
    if (layoutFlag) {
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
    if (parser.isSet(seedOption))
        world.setSeed(seed);
    world.setVisualScene(scene, density);

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("galacticchaos-nebula"),
                            new gc::NebulaTextureProvider);
    engine.rootContext()->setContextProperty(QStringLiteral("viewerWorld"), &world);
    engine.rootContext()->setContextProperty(QStringLiteral("viewerCapture"), &capture);
    engine.rootContext()->setContextProperty(QStringLiteral("viewerQuality"),
        density > 0 || qualityExplicit ? quality : -1);
    if (singleWindow && workArea.isValid()) {
        engine.rootContext()->setContextProperty(QStringLiteral("viewerWorkArea"),
                                                 workArea);
    }
    engine.load(QUrl::fromLocalFile(qmlPath));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "viewer: failed to load %s\n", qPrintable(qmlPath));
        return 1;
    }
    if (afterLoad)
        afterLoad();
    return app.exec();
}

#include "viewer_main.moc"
