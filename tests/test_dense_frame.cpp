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
#include "worldservice/simhost.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDataStream>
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

QVariantMap firstObjectOfKind(const QVariantList &objects, QLatin1String kind)
{
    for (const QVariant &entry : objects) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("kind")) == kind)
            return map;
    }
    return {};
}

QVariantMap shockFront(const QVariantList &objects)
{
    return firstObjectOfKind(objects, QLatin1String("shock-front"));
}

QVariantMap shockFrontById(const QVariantList &objects, const QString &id)
{
    for (const QVariant &entry : objects) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("kind")) == QLatin1String("shock-front")
            && map.value(QStringLiteral("id")).toString() == id)
            return map;
    }
    return {};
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
        pointOnly.radius = 0.5;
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
        diffuse.radius = 0.52;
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
            CHECK(first.radius == 0.5f);

            const gc::StarPoint second = pointAt(prepared.starPoints, 1);
            CHECK(second.x == 30.0);
            CHECK(second.y == 40.0);
            CHECK(second.red == 43);
            CHECK(second.green == 86);
            CHECK(second.blue == 130);
            CHECK(second.alpha == 173);
            CHECK(second.radius == 0.52f);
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
        expectedDiffuse.insert(QStringLiteral("radius"), 0.52);
        expectedDiffuse.insert(QStringLiteral("brightness"), 1.0);
        expectedDiffuse.insert(QStringLiteral("r"), 0.25);
        expectedDiffuse.insert(QStringLiteral("g"), 0.5);
        expectedDiffuse.insert(QStringLiteral("b"), 0.75);
        expectedDiffuse.insert(QStringLiteral("diffuseRadius"), 12.5);
        expectedDiffuse.insert(QStringLiteral("diffuseR"), 0.1);
        expectedDiffuse.insert(QStringLiteral("diffuseG"), 0.2);
        expectedDiffuse.insert(QStringLiteral("diffuseB"), 0.3);
        expectedDiffuse.insert(QStringLiteral("textured"), true);
        expectedDiffuse.insert(QStringLiteral("nativeCore"), true);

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

    // Both round Stars carry their radii through the native batch. The
    // renderer can resolve the giant and keep the small dwarf faint.
    {
        RenderObject dwarf;
        dwarf.kind = RenderKind::Star;
        dwarf.id = 1;
        dwarf.radius = 0.15;
        dwarf.brightness = 0.05;
        dwarf.red = 1.0;
        dwarf.green = 0.4;
        dwarf.blue = 0.2;
        dwarf.textured = true;
        RenderObject giant = dwarf;
        giant.id = 2;
        giant.radius = 2.4;
        giant.brightness = 0.85;
        RenderFrame frame;
        frame.objects = {dwarf, giant};

        const gc::DenseFrame prepared = gc::prepareDenseFrame(frame);
        CHECK(prepared.starPoints.size() == qsizetype(2 * sizeof(gc::StarPoint)));
        CHECK(prepared.canvasObjects.isEmpty());
        if (prepared.starPoints.size() == qsizetype(2 * sizeof(gc::StarPoint))) {
            const gc::StarPoint faint = pointAt(prepared.starPoints, 0);
            const gc::StarPoint bright = pointAt(prepared.starPoints, 1);
            CHECK(faint.radius == 0.15f);
            CHECK(bright.radius == 2.4f);
            CHECK(faint.red > faint.blue);
            CHECK(faint.alpha > 0 && faint.alpha < 10);
            CHECK(bright.alpha > faint.alpha);
        }

        QByteArray points;
        QVariantList scene;
        gc::splitStarFrame({gc::objectToMap(dwarf), gc::objectToMap(giant)}, points, scene);
        CHECK(points == prepared.starPoints);
        CHECK(scene == prepared.canvasObjects);
    }

    // --- 2. The real publishers agree on a dense Frame ----------------------
    {
        constexpr std::uint64_t kSeed = 24301;
        constexpr int kDensity = kDefaultVisualDensity;
        // Compress the waiting time for a natural age-triggered collapse
        // while keeping Survey's stock density and the real publishers.
        constexpr quint64 kCaptureTick = 146;
        WorldConfig config;
        config.massiveStarLifespan = 55.0; // first collapse at Tick 115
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

        ViewerWorld viewer(ViewerWorld::Mode::SingleWindow, config);
        viewer.setSeed(kSeed);
        viewer.setVisualScene(VisualScene::Survey, kDensity);
        CHECK(viewer.nativeStars());
        viewer.setSpeed(60.0);
        CHECK(viewer.runToTick(kCaptureTick));

        VisualSceneSettings visual;
        visual.density = kDensity;
        visual.scene = VisualScene::Survey;
        visual.config = config;
        WorldService service(topology, kSeed, 1.0 / 30.0, 600, 60.0,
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
        const QVariantMap viewerFrame = viewer.property("frame").toMap();
        CHECK(viewerFrame.value(QStringLiteral("tick")).toULongLong() == serviceTick);

        const QByteArray viewerPoints = viewerFrame.value(QStringLiteral("starPoints")).toByteArray();
        const QByteArray servicePoints =
            render.value(QStringLiteral("starPoints")).toByteArray();
        CHECK(!viewerPoints.isEmpty());
        CHECK(viewerPoints.size() % qsizetype(sizeof(gc::StarPoint)) == 0);
        CHECK(viewerPoints == servicePoints);

        const QVariantList viewerObjects = viewerFrame.value(QStringLiteral("canvasObjects")).toList();
        const QVariantList serviceObjects =
            render.value(QStringLiteral("objects")).toList();
        CHECK(!viewerObjects.isEmpty());
        CHECK(viewerObjects.size() == serviceObjects.size());
        for (int i = 0; i < viewerObjects.size() && i < serviceObjects.size(); ++i)
            CHECK(viewerObjects.at(i).toMap() == serviceObjects.at(i).toMap());

        const QVariantMap front = shockFront(viewerObjects);
        CHECK(!front.isEmpty());
        CHECK_NEAR(front.value(QStringLiteral("radius")).toDouble(), 3.5986, 1e-3);
        CHECK(front == shockFront(serviceObjects));
        const auto remnantKind = QLatin1String("supernova-remnant");
        const QVariantMap ejecta = firstObjectOfKind(viewerObjects, remnantKind);
        CHECK(!ejecta.value(QStringLiteral("ejectaSeed")).toString().isEmpty());
        CHECK(ejecta.contains(QStringLiteral("flash")));
        const QVariantList sectors = ejecta.value(QStringLiteral("litSectors")).toList();
        CHECK(sectors.size() == qsizetype(SupernovaRemnant::sectorCount));
        bool lit = false;
        for (const QVariant &sector : sectors)
            lit = lit || sector.toDouble() > 0.0;
        CHECK(lit);

        // A joining compatibility client sees the same active phase in its
        // full Snapshot and its packed equivalent.
        const QVariantMap snapshot = service.Snapshot();
        CHECK(snapshot.value(QStringLiteral("tick")).toULongLong() == kCaptureTick);
        CHECK(shockFront(snapshot.value(QStringLiteral("objects")).toList()) == front);
        CHECK(firstObjectOfKind(snapshot.value(QStringLiteral("objects")).toList(), remnantKind) == ejecta);
        const QVariantMap packed = service.SnapshotPacked();
        CHECK(packed.value(QStringLiteral("tick")).toULongLong() == kCaptureTick);
        QDataStream stream(packed.value(QStringLiteral("packedObjects")).toByteArray());
        stream.setVersion(QDataStream::Qt_6_0);
        QVariantList unpacked;
        stream >> unpacked;
        CHECK(stream.status() == QDataStream::Ok);
        CHECK(shockFront(unpacked) == front);
        CHECK(firstObjectOfKind(unpacked, remnantKind) == ejecta);

        int publications = 0;
        QVariantMap steppedFrame;
        const auto subscription = QObject::connect(&viewer, &ViewerWorld::frameChanged,
            [&]() {
                ++publications;
                steppedFrame = viewer.property("frame").toMap();
            });
        CHECK(viewer.stepOnce());
        QObject::disconnect(subscription);
        CHECK(publications == 1);
        CHECK(steppedFrame.value(QStringLiteral("tick")).toULongLong() == kCaptureTick + 1);
        const QVariantList nextObjects = steppedFrame.value(QStringLiteral("canvasObjects")).toList();
        const QByteArray nextPoints = steppedFrame.value(QStringLiteral("starPoints")).toByteArray();
        CHECK(nextPoints != viewerPoints);
        CHECK(shockFront(nextObjects).value(QStringLiteral("radius")).toDouble()
              > front.value(QStringLiteral("radius")).toDouble());
        CHECK(viewer.seekToTick(kCaptureTick));
        CHECK(waitUntil([&]() { return !viewer.seeking(); }, 15000));
        CHECK(viewer.tick() == kCaptureTick);
        CHECK(viewer.objects() == viewerObjects);
        CHECK(viewer.starPoints() == viewerPoints);
        CHECK(viewer.stepOnce());
        CHECK(viewer.objects() == nextObjects);
        CHECK(viewer.starPoints() == nextPoints);

        // The physical front finished its sweep, but the presentation-only
        // ring tail keeps the same identity and frozen reach while fading.
        constexpr quint64 kTailTick = 230;
        CHECK(service.SetCaptureTick(kTailTick));
        CHECK(waitUntil([&]() {
            return service.tick() == kTailTick
                && service.SnapshotRender().value(QStringLiteral("tick")).toULongLong() == kTailTick;
        }, 15000));
        const QVariantMap tailFront =
            shockFront(service.SnapshotRender().value(QStringLiteral("objects")).toList());
        CHECK(!tailFront.isEmpty());
        CHECK(tailFront.value(QStringLiteral("id")) == front.value(QStringLiteral("id")));
        CHECK(tailFront.value(QStringLiteral("radius")).toDouble()
              > front.value(QStringLiteral("radius")).toDouble());
        const double tailBrightness = tailFront.value(QStringLiteral("brightness")).toDouble();
        CHECK(tailBrightness > 0.0 && tailBrightness < 0.2);
        CHECK(tailFront == shockFront(service.Snapshot().value(QStringLiteral("objects")).toList()));

        // Compatibility deltas retire the same front that the dense renderer
        // omits once expansion and its short optical tail have finished. A
        // second collapse has started by now, so match the first front's id.
        constexpr quint64 kAfterFront = 262;
        CHECK(service.SetCaptureTick(kAfterFront));
        CHECK(waitUntil([&]() {
            return service.tick() == kAfterFront
                && service.SnapshotRender().value(QStringLiteral("tick")).toULongLong() == kAfterFront;
        }, 15000));
        const QString firstFrontId = front.value(QStringLiteral("id")).toString();
        CHECK(shockFrontById(service.SnapshotRender().value(QStringLiteral("objects")).toList(),
                             firstFrontId).isEmpty());
        CHECK(shockFrontById(service.Snapshot().value(QStringLiteral("objects")).toList(),
                             firstFrontId).isEmpty());
        const QVariantList deltas = service.QueryDelta(kCaptureTick).value(QStringLiteral("deltas")).toList();
        bool retiredFront = false;
        for (const QVariant &entry : deltas) {
            const QVariantMap change = shockFront(entry.toMap().value(QStringLiteral("objects")).toList());
            if (change.value(QStringLiteral("id")) == front.value(QStringLiteral("id"))
                && change.value(QStringLiteral("removed")).toBool())
                retiredFront = true;
        }
        CHECK(retiredFront);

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
