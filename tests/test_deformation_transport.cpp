// Ticket #82: visible tidal deformation follows the shared render transport.
//
// A deformed Star/CentralMass/Debris carries stretch, narrow and stretchAngle
// through the RenderObject -> wire map encoder and the dense Frame split. A
// deformed Star leaves the native point batch and is drawn by the Canvas
// layers, and returning to an undeformed state publishes explicit 1/1/0 reset
// values so a delta client's merged object cannot keep a stale shape.
#include "core/viewmodel.h"
#include "core/world.h"
#include "render/denseframe.h"
#include "render/starpoints.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <QByteArray>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <cstdint>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

WorldConfig controlledConfig()
{
    WorldConfig config;
    config.density.starsPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.galaxiesPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.minStarsPerGalaxy = 1;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.enableGalaxyDynamics = false;
    config.enableStarMergers = false;
    config.enableBlackHoles = true;
    config.massiveStarMassThreshold = 1.0e9;
    config.blackHoleStarMassThreshold = 1.0e9;
    config.blackHoleInitialDriftSpeed = 0.0;
    config.blackHoleGalaxyPull = 0.0;
    config.blackHoleMaxSpeed = 1.0e9;
    config.blackHoleGalaxySwallowFactor = 0.0;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    config.tidalStrippingRate = 0.0;
    return config;
}

void plantStar(World &world, std::uint64_t id, double mass, const Vec2 &position,
               const Vec2 &velocity)
{
    Star star;
    star.id = id;
    star.mass = mass;
    star.position = position;
    star.velocity = velocity;
    world.galaxies().front().stars.push_back(star);
}

World makeWorld(std::uint64_t seed)
{
    World world = World::generate(oneDisplay(), seed, controlledConfig());
    world.galaxies().resize(1);
    Galaxy &galaxy = world.galaxies().front();
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.center = {100.0, 100.0};
    galaxy.velocity = {};
    galaxy.radius = 2000.0;
    galaxy.central.position = galaxy.center;
    galaxy.central.mass = 1.0e-9;
    galaxy.central.type = CentralMassType::DenseCore;
    world.blackHoles().clear();
    return world;
}

void addHole(World &world, std::uint64_t id, double mass, const Vec2 &position,
             const Vec2 &velocity)
{
    BlackHole hole;
    hole.id = id;
    hole.mass = mass;
    hole.position = position;
    hole.velocity = velocity;
    hole.originGalaxyId = world.galaxies().front().id;
    world.blackHoles().push_back(hole);
}

QVariantMap findId(const QVariantList &list, const QString &id)
{
    for (const QVariant &entry : list) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("id")).toString() == id) {
            return map;
        }
    }
    return {};
}

std::uint64_t pointCount(const QByteArray &points)
{
    return static_cast<std::uint64_t>(points.size() / qsizetype(sizeof(gc::StarPoint)));
}

} // namespace

int main()
{
    // --- Deformed objects serialize their shape through the shared map -----
    {
        World world = makeWorld(830);
        addHole(world, 801, 1000.0, {960.0, 540.0}, {});
        // 901 is inside the tidal deformation zone; 902 stays undeformed.
        plantStar(world, 901, 2.0, {963.0, 540.0}, {});
        plantStar(world, 902, 2.0, {500.0, 500.0}, {});

        const RenderFrame frame = buildViewModel(world);
        const RenderObject *deformed = nullptr;
        const RenderObject *plain = nullptr;
        for (const RenderObject &object : frame.objects) {
            if (object.id == 901)
                deformed = &object;
            if (object.id == 902)
                plain = &object;
        }
        CHECK(deformed != nullptr);
        CHECK(plain != nullptr);
        if (deformed == nullptr || plain == nullptr) {
            return gctest::report("worldservice-deformation-transport");
        }
        CHECK(deformed->stretch > 1.0);
        CHECK(deformed->narrow < 1.0);
        CHECK(plain->stretch == 1.0);
        CHECK(plain->narrow == 1.0);

        const QVariantMap deformedMap = gc::objectToMap(*deformed);
        CHECK(deformedMap.value(QStringLiteral("stretch")).toDouble() == deformed->stretch);
        CHECK(deformedMap.value(QStringLiteral("narrow")).toDouble() == deformed->narrow);
        CHECK(deformedMap.value(QStringLiteral("stretchAngle")).toDouble()
              == deformed->stretchAngle);
        for (const RenderObject &object : frame.objects) {
            if (object.id == 902) {
                const QVariantMap plainMap = gc::objectToMap(object);
                CHECK(!plainMap.contains(QStringLiteral("stretch")));
                CHECK(!plainMap.contains(QStringLiteral("narrow")));
                CHECK(!plainMap.contains(QStringLiteral("stretchAngle")));
            }
        }

        // The dense split sends deformed Stars to the Canvas layers with
        // their shape fields, and keeps undeformed Stars as native points.
        const gc::DenseFrame dense = gc::prepareDenseFrame(frame);
        CHECK(pointCount(dense.starPoints) == 1);
        const QVariantMap canvasDeformed = findId(dense.canvasObjects, QStringLiteral("901"));
        CHECK(!canvasDeformed.isEmpty());
        CHECK(canvasDeformed.value(QStringLiteral("stretch")).toDouble() > 1.0);
        CHECK(canvasDeformed.value(QStringLiteral("narrow")).toDouble() < 1.0);
        CHECK(canvasDeformed.contains(QStringLiteral("stretchAngle")));
        CHECK(findId(dense.canvasObjects, QStringLiteral("902")).isEmpty());
    }

    // --- Publisher emits shape changes and explicit resets on release ------
    {
        World world = makeWorld(831);
        addHole(world, 801, 1000.0, {940.0, 542.0}, {120.0, 0.0});
        plantStar(world, 901, 2.0, {960.0, 540.0}, {});
        gc::SimulationHost host(world);

        const gc::PublishFrame first = host.publish(0.0);
        const QVariantMap initial = findId(first.all, QStringLiteral("901"));
        CHECK(!initial.isEmpty());
        CHECK(!initial.contains(QStringLiteral("stretch"))); // undeformed at rest

        // Advance to the strongest visible pass.
        gc::PublishFrame deformedFrame;
        double maxStretch = 1.0;
        for (int i = 0; i < 80; ++i) {
            host.stepOnce();
            const gc::PublishFrame frame = host.publish(double(i + 1) * 0.001);
            const QVariantMap map = findId(frame.all, QStringLiteral("901"));
            const double stretch = map.value(QStringLiteral("stretch")).toDouble();
            if (stretch > maxStretch) {
                maxStretch = stretch;
                deformedFrame = frame;
            }
        }
        CHECK(maxStretch > 1.5);
        const QVariantMap deformed = findId(deformedFrame.changed, QStringLiteral("901"));
        CHECK(!deformed.isEmpty());
        CHECK(deformed.value(QStringLiteral("stretch")).toDouble() > 1.0);
        CHECK(deformed.value(QStringLiteral("narrow")).toDouble() < 1.0);

        // A static near pass starts deformed, then moving the hole far away
        // returns the surviving Star to round with explicit reset values.
        World resetWorld = makeWorld(834);
        addHole(resetWorld, 801, 1000.0, {963.0, 540.0}, {});
        plantStar(resetWorld, 901, 2.0, {960.0, 540.0}, {});
        gc::SimulationHost resetHost(resetWorld);
        const gc::PublishFrame near = resetHost.publish(0.0);
        const QVariantMap nearMap = findId(near.changed, QStringLiteral("901"));
        CHECK(nearMap.value(QStringLiteral("stretch")).toDouble() > 1.0);
        CHECK(nearMap.value(QStringLiteral("narrow")).toDouble() < 1.0);

        resetHost.world().blackHoles().front().position = {1800.0, 900.0};
        const gc::PublishFrame cleared = resetHost.publish(1.0 / 30.0);
        const QVariantMap reset = findId(cleared.changed, QStringLiteral("901"));
        CHECK(!reset.isEmpty());
        CHECK(reset.value(QStringLiteral("stretch")).toDouble() == 1.0);
        CHECK(reset.value(QStringLiteral("narrow")).toDouble() == 1.0);
        CHECK(reset.value(QStringLiteral("stretchAngle")).toDouble() == 0.0);

        // A full Snapshot (frame.all) stays canonical on the reset tick: the
        // explicit reset fields belong only to the outgoing delta, not to the
        // authoritative object map compared with the Viewer projection.
        const QVariantMap clearedAll = findId(cleared.all, QStringLiteral("901"));
        CHECK(!clearedAll.isEmpty());
        CHECK(!clearedAll.contains(QStringLiteral("stretch")));
        CHECK(!clearedAll.contains(QStringLiteral("narrow")));
        CHECK(!clearedAll.contains(QStringLiteral("stretchAngle")));
        const RenderFrame clearedProjection = buildViewModel(resetHost.world());
        for (const RenderObject &object : clearedProjection.objects) {
            if (object.id == 901) {
                CHECK(clearedAll == gc::objectToMap(object));
                CHECK(!gc::objectToMap(object).contains(QStringLiteral("stretch")));
            }
        }

        // The delta baseline is canonical too: republishing the unchanged
        // World emits no change while its full Snapshot remains canonical.
        const gc::PublishFrame repeated = resetHost.publish(2.0 / 30.0);
        CHECK(repeated.changed.isEmpty());
        const QVariantMap repeatedAll = findId(repeated.all, QStringLiteral("901"));
        CHECK(!repeatedAll.isEmpty());
        CHECK(repeatedAll == clearedAll);
        CHECK(!repeatedAll.contains(QStringLiteral("stretch")));
        CHECK(!repeatedAll.contains(QStringLiteral("narrow")));
        CHECK(!repeatedAll.contains(QStringLiteral("stretchAngle")));

        // A legacy sparse delta client merges maps. Applying the reset clears
        // the old shape fields, and splitStarFrame routes the Star back to
        // points (as dense frames do for canonical round objects).
        QVariantMap merged = nearMap;
        for (auto it = reset.cbegin(); it != reset.cend(); ++it)
            merged.insert(it.key(), it.value());
        CHECK(merged.value(QStringLiteral("stretch")).toDouble() == 1.0);
        CHECK(merged.value(QStringLiteral("narrow")).toDouble() == 1.0);
        CHECK(merged.value(QStringLiteral("stretchAngle")).toDouble() == 0.0);

        QVariantList objects;
        objects.append(merged);
        QByteArray points;
        QVariantList scene;
        gc::splitStarFrame(objects, points, scene);
        CHECK(pointCount(points) == 1);
        CHECK(scene.isEmpty());

        QVariantList denseObjects;
        denseObjects.append(clearedAll);
        gc::splitStarFrame(denseObjects, points, scene);
        CHECK(pointCount(points) == 1);
        CHECK(scene.isEmpty());
    }

    // --- CentralMass and Debris shapes use the same map keys ---------------
    {
        World world = makeWorld(832);
        addHole(world, 801, 1000.0, {960.0, 540.0}, {});
        Galaxy &galaxy = world.galaxies().front();
        galaxy.center = {961.5, 540.0};
        galaxy.central.position = galaxy.center;
        galaxy.central.mass = 3000.0;
        galaxy.central.type = CentralMassType::DenseCore;
        const RenderFrame frame = buildViewModel(world);
        const RenderObject *core = nullptr;
        for (const RenderObject &object : frame.objects) {
            if (object.id == galaxy.central.id)
                core = &object;
        }
        CHECK(core != nullptr);
        if (core != nullptr) {
            CHECK(core->stretch > 1.0);
            const QVariantMap map = gc::objectToMap(*core);
            CHECK(map.value(QStringLiteral("stretch")).toDouble() == core->stretch);
            CHECK(map.value(QStringLiteral("narrow")).toDouble() == core->narrow);
            CHECK(map.contains(QStringLiteral("stretchAngle")));
        }

        // Debris uses the StarLayer path and keeps its shape fields through
        // the dense split (never native points).
        WorldConfig config = controlledConfig();
        config.tidalStrippingRate = 1.0;
        World stripping = World::generate(oneDisplay(), 833, config);
        stripping.galaxies().resize(1);
        Galaxy &host = stripping.galaxies().front();
        host.stars.clear();
        host.remnants.clear();
        host.center = {100.0, 100.0};
        host.velocity = {};
        host.radius = 2000.0;
        host.central.position = host.center;
        host.central.mass = 1.0e-9;
        host.central.type = CentralMassType::DenseCore;
        stripping.blackHoles().clear();
        plantStar(stripping, 901, 2.0, {960.0, 540.0}, {});
        addHole(stripping, 801, 1000.0, {940.0, 542.0}, {120.0, 0.0});
        int guard = 0;
        while (stripping.debris().empty() && guard++ < 300)
            stripping.step();
        CHECK(!stripping.debris().empty());
        if (!stripping.debris().empty()) {
            const RenderFrame debrisFrame = buildViewModel(stripping);
            bool sawDebris = false;
            for (const RenderObject &object : debrisFrame.objects) {
                if (object.kind == RenderKind::Debris && object.stretch > 1.0) {
                    sawDebris = true;
                    const QVariantMap map = gc::objectToMap(object);
                    CHECK(map.value(QStringLiteral("kind")).toString()
                          == QStringLiteral("debris"));
                    CHECK(map.value(QStringLiteral("stretch")).toDouble() > 1.0);
                    CHECK(map.value(QStringLiteral("narrow")).toDouble() < 1.0);
                    CHECK(map.contains(QStringLiteral("stretchAngle")));
                }
            }
            CHECK(sawDebris);
        }
    }

    return gctest::report("worldservice-deformation-transport");
}
