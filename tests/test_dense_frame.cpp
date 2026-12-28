// Dense Frame preparation shared by the Viewer and WorldService.
//
// 1. The render module's Frame-preparation interface turns a projected Frame
//    into native Star point bytes and the ordered Canvas object list. The
//    explicit fixture pins the split with worked values, so a bug shared by
//    both publishers still fails.
// 2. The real ViewerWorld and WorldService prepare the same dense World at an
//    exact capture tick. Their tick, Star point bytes and full ordered Canvas
//    object list must match exactly.
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "render/denseframe.h"
#include "render/starpoints.h"
#include "test_support.h"
#include "viewerworld.h"
#include "worldservice/service.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QVariantList>
#include <QVariantMap>
#include <QTemporaryDir>

#include <cstdint>
#include <cstring>
#include <functional>

using namespace galactic;

namespace {

QVariantMap outputMap(const char *id, double x, double y, double width, double height,
                      double dpr = 1.0)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromLatin1(id));
    map.insert(QStringLiteral("x"), x);
    map.insert(QStringLiteral("y"), y);
    map.insert(QStringLiteral("width"), width);
    map.insert(QStringLiteral("height"), height);
    map.insert(QStringLiteral("dpr"), dpr);
    return map;
}

gc::StarPoint pointAt(const QByteArray &points, int index)
{
    gc::StarPoint point{};
    std::memcpy(&point, points.constData() + index * sizeof(point), sizeof(point));
    return point;
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // --- 1. The shared module pins the dense split rules --------------------
    {
        RenderObject pointOnly;
        pointOnly.id = 1;
        pointOnly.kind = RenderKind::Star;
        pointOnly.x = 10.0;
        pointOnly.y = 20.0;
        pointOnly.radius = 1.5;
        pointOnly.brightness = 0.5;
        pointOnly.red = 1.0;
        pointOnly.green = 0.5;
        pointOnly.blue = 0.25;

        RenderObject central;
        central.id = 5;
        central.kind = RenderKind::CentralMass;
        central.x = 25.0;
        central.y = 35.0;
        central.radius = 3.5;
        central.brightness = 0.8;
        central.red = 0.9;
        central.green = 0.8;
        central.blue = 0.7;

        RenderObject diffuse = pointOnly;
        diffuse.id = 2;
        diffuse.x = 30.0;
        diffuse.y = 40.0;
        diffuse.radius = 2.0;
        diffuse.brightness = 1.0;
        diffuse.red = 0.25;
        diffuse.green = 0.5;
        diffuse.blue = 0.75;
        diffuse.diffuseRadius = 12.5;
        diffuse.diffuseColor = {0.1, 0.2, 0.3};
        diffuse.textured = true;

        RenderObject nebula;
        nebula.id = 3;
        nebula.kind = RenderKind::Nebula;
        nebula.x = 50.0;
        nebula.y = 60.0;
        nebula.radius = 80.0;
        nebula.brightness = 0.4;
        nebula.red = 0.55;
        nebula.green = 0.45;
        nebula.blue = 0.85;
        nebula.textured = true;

        RenderObject remnant;
        remnant.id = 4;
        remnant.kind = RenderKind::SupernovaRemnant;
        remnant.x = 70.0;
        remnant.y = 80.0;
        remnant.radius = 15.0;
        remnant.brightness = 0.25;
        remnant.red = 1.0;
        remnant.green = 0.55;
        remnant.blue = 0.4;
        remnant.textured = true;

        RenderObject debris;
        debris.id = 6;
        debris.kind = RenderKind::Debris;
        debris.x = 90.0;
        debris.y = 100.0;
        debris.radius = 0.9;
        debris.brightness = 0.8;
        debris.red = 1.0;
        debris.green = 0.68;
        debris.blue = 0.36;

        RenderFrame frame;
        frame.objects = {pointOnly, central, diffuse, debris};
        frame.clouds = {nebula, remnant};

        const gc::DenseFrame prepared = gc::prepareDenseFrame(frame);

        // Every Star produces one native point: the point-only Star first,
        // then the diffuse Star. Channel values are the worked premultiplied
        // colour values from the existing Star point packing.
        CHECK(prepared.starPoints.size() == qsizetype(2 * sizeof(gc::StarPoint)));
        if (prepared.starPoints.size() == qsizetype(2 * sizeof(gc::StarPoint))) {
            const gc::StarPoint first = pointAt(prepared.starPoints, 0);
            CHECK(first.x == 10.0);
            CHECK(first.y == 20.0);
            CHECK(first.red == 86);
            CHECK(first.green == 43);
            CHECK(first.blue == 21);
            CHECK(first.alpha == 86);
            CHECK(first.padding == 0);

            const gc::StarPoint second = pointAt(prepared.starPoints, 1);
            CHECK(second.x == 30.0);
            CHECK(second.y == 40.0);
            CHECK(second.red == 43);
            CHECK(second.green == 86);
            CHECK(second.blue == 130);
            CHECK(second.alpha == 173);
            CHECK(second.padding == 0);
        }

        // Point-only Stars leave Canvas; other objects keep their Frame
        // position relative to diffuse Stars; appended Nebula and Supernova
        // remnant entries follow in Frame order.
        QVariantMap expectedCentral;
        expectedCentral.insert(QStringLiteral("id"), QStringLiteral("5"));
        expectedCentral.insert(QStringLiteral("kind"), QStringLiteral("central"));
        expectedCentral.insert(QStringLiteral("x"), 25.0);
        expectedCentral.insert(QStringLiteral("y"), 35.0);
        expectedCentral.insert(QStringLiteral("radius"), 3.5);
        expectedCentral.insert(QStringLiteral("brightness"), 0.8);
        expectedCentral.insert(QStringLiteral("r"), 0.9);
        expectedCentral.insert(QStringLiteral("g"), 0.8);
        expectedCentral.insert(QStringLiteral("b"), 0.7);

        QVariantMap expectedDiffuse;
        expectedDiffuse.insert(QStringLiteral("id"), QStringLiteral("2"));
        expectedDiffuse.insert(QStringLiteral("kind"), QStringLiteral("star"));
        expectedDiffuse.insert(QStringLiteral("x"), 30.0);
        expectedDiffuse.insert(QStringLiteral("y"), 40.0);
        expectedDiffuse.insert(QStringLiteral("radius"), 2.0);
        expectedDiffuse.insert(QStringLiteral("brightness"), 1.0);
        expectedDiffuse.insert(QStringLiteral("r"), 0.25);
        expectedDiffuse.insert(QStringLiteral("g"), 0.5);
        expectedDiffuse.insert(QStringLiteral("b"), 0.75);
        expectedDiffuse.insert(QStringLiteral("diffuseRadius"), 12.5);
        expectedDiffuse.insert(QStringLiteral("diffuseR"), 0.1);
        expectedDiffuse.insert(QStringLiteral("diffuseG"), 0.2);
        expectedDiffuse.insert(QStringLiteral("diffuseB"), 0.3);
        expectedDiffuse.insert(QStringLiteral("textured"), true);

        QVariantMap expectedNebula;
        expectedNebula.insert(QStringLiteral("id"), QStringLiteral("3"));
        expectedNebula.insert(QStringLiteral("kind"), QStringLiteral("nebula"));
        expectedNebula.insert(QStringLiteral("x"), 50.0);
        expectedNebula.insert(QStringLiteral("y"), 60.0);
        expectedNebula.insert(QStringLiteral("radius"), 80.0);
        expectedNebula.insert(QStringLiteral("brightness"), 0.4);
        expectedNebula.insert(QStringLiteral("r"), 0.55);
        expectedNebula.insert(QStringLiteral("g"), 0.45);
        expectedNebula.insert(QStringLiteral("b"), 0.85);
        expectedNebula.insert(QStringLiteral("textured"), true);
        expectedNebula.insert(QStringLiteral("nebulaType"), 0);
        expectedNebula.insert(QStringLiteral("nebulaSeed"), QStringLiteral("0"));
        expectedNebula.insert(QStringLiteral("nebulaRotation"), 0.0);

        QVariantMap expectedRemnant;
        expectedRemnant.insert(QStringLiteral("id"), QStringLiteral("4"));
        expectedRemnant.insert(QStringLiteral("kind"), QStringLiteral("supernova-remnant"));
        expectedRemnant.insert(QStringLiteral("x"), 70.0);
        expectedRemnant.insert(QStringLiteral("y"), 80.0);
        expectedRemnant.insert(QStringLiteral("radius"), 15.0);
        expectedRemnant.insert(QStringLiteral("brightness"), 0.25);
        expectedRemnant.insert(QStringLiteral("r"), 1.0);
        expectedRemnant.insert(QStringLiteral("g"), 0.55);
        expectedRemnant.insert(QStringLiteral("b"), 0.4);
        expectedRemnant.insert(QStringLiteral("textured"), true);

        QVariantMap expectedDebris;
        expectedDebris.insert(QStringLiteral("id"), QStringLiteral("6"));
        expectedDebris.insert(QStringLiteral("kind"), QStringLiteral("debris"));
        expectedDebris.insert(QStringLiteral("x"), 90.0);
        expectedDebris.insert(QStringLiteral("y"), 100.0);
        expectedDebris.insert(QStringLiteral("radius"), 0.9);
        expectedDebris.insert(QStringLiteral("brightness"), 0.8);
        expectedDebris.insert(QStringLiteral("r"), 1.0);
        expectedDebris.insert(QStringLiteral("g"), 0.68);
        expectedDebris.insert(QStringLiteral("b"), 0.36);

        CHECK(prepared.canvasObjects.size() == 5);
        if (prepared.canvasObjects.size() == 5) {
            CHECK(prepared.canvasObjects.at(0).toMap() == expectedCentral);
            CHECK(prepared.canvasObjects.at(1).toMap() == expectedDiffuse);
            CHECK(prepared.canvasObjects.at(2).toMap() == expectedDebris);
            CHECK(prepared.canvasObjects.at(3).toMap() == expectedNebula);
            CHECK(prepared.canvasObjects.at(4).toMap() == expectedRemnant);
        }
    }

    // --- 2. The real publishers agree on a dense Frame ----------------------
    {
        constexpr std::uint64_t kSeed = 24301;
        constexpr int kDensity = kDefaultVisualDensity;
        constexpr quint64 kCaptureTick = 120;
        const Topology topology(
            {DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});

        QTemporaryDir stateDir;
        CHECK(stateDir.isValid());
        if (!stateDir.isValid())
            return gctest::report("worldservice-dense-frame-parity");

        const QByteArray previousStateHome = qgetenv("XDG_STATE_HOME");
        const bool stateHomeSet = qputenv("XDG_STATE_HOME", stateDir.path().toUtf8());
        CHECK(stateHomeSet);
        if (!stateHomeSet) {
            if (previousStateHome.isEmpty())
                qunsetenv("XDG_STATE_HOME");
            else
                qputenv("XDG_STATE_HOME", previousStateHome);
            return gctest::report("worldservice-dense-frame-parity");
        }

        const QByteArray previousCapture = qgetenv("GALACTIC_CHAOS_CAPTURE");
        qputenv("GALACTIC_CHAOS_CAPTURE", "1");

        ViewerWorld viewer;
        CHECK(viewer.layoutDir()
              == QDir(stateDir.path()).filePath(QStringLiteral("galactic-chaos-viewer/layouts")));
        CHECK(QDir(viewer.layoutDir()).exists());
        CHECK(viewer.setOutputs({outputMap("DP-1", 0.0, 0.0, 1920.0, 1080.0)}));
        viewer.setSeed(kSeed);
        viewer.setVisualScene(VisualScene::Survey, kDensity);
        CHECK(viewer.nativeStars());
        CHECK(viewer.runToTick(kCaptureTick));

        VisualSceneSettings visual;
        visual.density = kDensity;
        visual.scene = VisualScene::Survey;
        WorldService service(topology, kSeed, 1.0 / 30.0, 600, 1.0,
                             WorldService::WorldSettings{visual});
        CHECK(service.SetCaptureTick(kCaptureTick));

        const bool viewerCaptured = waitUntil(
            [&]() { return viewer.tick() == kCaptureTick; }, 15000);
        CHECK(viewerCaptured);
        CHECK(viewer.tick() == kCaptureTick);

        const bool servicePublished = waitUntil(
            [&]() { return service.tick() == kCaptureTick; }, 15000);
        CHECK(servicePublished);

        QVariantMap render;
        QElapsedTimer renderWait;
        renderWait.start();
        while (renderWait.elapsed() < 5000) {
            render = service.SnapshotRender();
            if (render.value(QStringLiteral("tick")).toULongLong() == kCaptureTick)
                break;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }

        const quint64 serviceTick = render.value(QStringLiteral("tick")).toULongLong();
        CHECK(serviceTick == kCaptureTick);
        CHECK(render.value(QStringLiteral("nativeStars")).toBool());
        CHECK(viewer.tick() == serviceTick);

        const QByteArray viewerPoints = viewer.starPoints();
        const QByteArray servicePoints =
            render.value(QStringLiteral("starPoints")).toByteArray();
        CHECK(!viewerPoints.isEmpty());
        CHECK(viewerPoints.size() % qsizetype(sizeof(gc::StarPoint)) == 0);
        CHECK(viewerPoints == servicePoints);

        const QVariantList viewerObjects = viewer.objects();
        const QVariantList serviceObjects =
            render.value(QStringLiteral("objects")).toList();
        CHECK(!viewerObjects.isEmpty());
        CHECK(viewerObjects.size() == serviceObjects.size());
        for (int i = 0; i < viewerObjects.size() && i < serviceObjects.size(); ++i)
            CHECK(viewerObjects.at(i).toMap() == serviceObjects.at(i).toMap());

        int canvasStars = 0;
        int canvasNebulae = 0;
        for (const QVariant &entry : viewerObjects) {
            const QString kind = entry.toMap().value(QStringLiteral("kind")).toString();
            if (kind == QLatin1String("star"))
                ++canvasStars;
            else if (kind == QLatin1String("nebula"))
                ++canvasNebulae;
        }
        const int nativeStars = int(viewerPoints.size() / qsizetype(sizeof(gc::StarPoint)));
        CHECK(canvasStars > 0);
        CHECK(canvasNebulae > 0);
        CHECK(nativeStars > canvasStars);

        if (previousCapture.isEmpty())
            qunsetenv("GALACTIC_CHAOS_CAPTURE");
        else
            qputenv("GALACTIC_CHAOS_CAPTURE", previousCapture);

        if (previousStateHome.isEmpty())
            qunsetenv("XDG_STATE_HOME");
        else
            qputenv("XDG_STATE_HOME", previousStateHome);
    }

    return gctest::report("worldservice-dense-frame-parity");
}
