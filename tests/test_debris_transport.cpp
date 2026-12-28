// Ticket #81: debris follows the shared render/transport path.
//
// A tidally stripped debris piece is published by the WorldService adapter as
// kind "debris" with its World position/radius/brightness/colour, and when it
// disappears (capture, escape or fade) the next publish carries a `removed`
// tombstone of the same kind through the shared encoder.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>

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
    config.debrisLifetimeSeconds = 0.5;
    return config;
}

World strippingWorld()
{
    World world = World::generate(oneDisplay(), 813, controlledConfig());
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

    Star star;
    star.id = 904;
    star.mass = 2.0;
    star.position = {960.0, 540.0};
    galaxy.stars.push_back(star);

    BlackHole hole;
    hole.id = 804;
    hole.mass = 1000.0;
    hole.position = {900.0, 541.5};
    hole.velocity = {120.0, 0.0};
    hole.originGalaxyId = galaxy.id;
    world.blackHoles().push_back(hole);
    return world;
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

} // namespace

int main()
{
    World world = strippingWorld();
    while (world.debris().empty() && world.tick() < 400) {
        world.step();
    }
    CHECK(!world.debris().empty());
    if (world.debris().empty()) {
        return gctest::report("worldservice-debris-transport");
    }
    const std::uint64_t debrisId = world.debris().front().id;
    const QString id = QString::number(debrisId);

    gc::SimulationHost host(world);
    const gc::PublishFrame first = host.publish(0.0);
    const QVariantMap published = findId(first.all, id);
    CHECK(!published.isEmpty());
    CHECK(published.value(QStringLiteral("kind")).toString() == QStringLiteral("debris"));
    CHECK(published.value(QStringLiteral("radius")).toDouble() > 0.0);
    CHECK(published.value(QStringLiteral("brightness")).toDouble() > 0.0);
    CHECK(!published.contains(QStringLiteral("removed")));

    // Let the short-lived debris fade; the next publish tombstones the id
    // with the same wire kind so clients drop it.
    for (int i = 0; i < 120; ++i) {
        host.stepOnce();
    }
    const gc::PublishFrame after = host.publish(0.0);
    const QVariantMap tombstone = findId(after.changed, id);
    CHECK(!tombstone.isEmpty());
    CHECK(tombstone.value(QStringLiteral("removed")).toBool());
    CHECK(tombstone.value(QStringLiteral("kind")).toString() == QStringLiteral("debris"));
    CHECK(findId(after.all, id).isEmpty());

    // The core Frame publishes the same debris as RenderKind::Debris.
    const RenderFrame frame = buildViewModel(world);
    bool sawRenderDebris = false;
    for (const RenderObject &object : frame.objects) {
        if (object.kind == RenderKind::Debris) {
            sawRenderDebris = true;
        }
    }
    CHECK(sawRenderDebris || world.debris().empty());

    return gctest::report("worldservice-debris-transport");
}
