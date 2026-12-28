// One mapping from the World to what is drawn: for one World and tick, the
// Viewer's object list equals the publisher's (simhost) object list. Both come
// from the same core view model through the single shared RenderObject ->
// wire-dict encoder. This is an adapter-level check of the path
// runtime/viewer/viewerworld.cpp takes; it does not launch the Viewer binary.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <QVariantList>
#include <QVariantMap>

#include <cstdint>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();
    const std::uint64_t seed = 0x5EEDULL;

    // A World advanced a fixed number of ticks.
    World world = World::generate(topology, seed);
    for (int i = 0; i < 120; ++i) {
        world.step();
    }

    // Publisher: same seed/topology, stepped to the same tick, then published.
    gc::SimulationHost host(topology, seed);
    while (host.world().tick() < world.tick()) {
        host.stepOnce();
    }
    const gc::PublishFrame frame = host.publish(0.0);

    // Viewer: build the object list from the core view model through the shared
    // encoder, exactly as runtime/viewer/viewerworld.cpp does.
    const RenderFrame viewFrame = buildViewModel(world);
    QVariantList viewerList;
    viewerList.reserve(int(viewFrame.objects.size() + viewFrame.clouds.size()));
    for (const RenderObject &object : viewFrame.objects) {
        viewerList.push_back(gc::objectToMap(object));
    }
    for (const RenderObject &cloud : viewFrame.clouds) {
        viewerList.push_back(gc::objectToMap(cloud));
    }

    CHECK(viewerList.size() == frame.all.size());
    CHECK(viewerList.size() > 0);
    for (int i = 0; i < viewerList.size() && i < frame.all.size(); ++i) {
        CHECK(viewerList[i].toMap() == frame.all[i].toMap());
    }

    // A dense core consumed at a horizon and a partial Nebula capture still
    // publish the same ordered object list through both adapters, and the
    // consumed core is tombstoned for the wallpaper client.
    {
        WorldConfig config;
        config.density.starsPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
        config.density.galaxiesPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
        config.density.minStarsPerGalaxy = 1;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000.0;
        config.dust.nebulaePerLogicalPixelSquared = 0.0;
        config.dust.minNebulae = 1;
        config.dust.maxNebulae = 1;
        config.dust.nebulaFocus = Vec2{500.0, 500.0};
        config.dust.nebulaRadiusFactor = 0.05;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.enableGalaxyDynamics = false;
        config.galaxyMergeRadiusFactor = 0.0;
        config.enableStarMergers = false;
        config.massiveStarMassThreshold = 1.0e9;
        config.blackHoleStarMassThreshold = 1.0e9;
        config.blackHoleHorizonScale = 1.0;
        config.blackHoleInitialDriftSpeed = 0.0;
        config.blackHoleGalaxyPull = 0.0;
        config.blackHoleMaxSpeed = 1.0e6;
        config.blackHoleIdleSeconds = 1.0e9;
        config.blackHoleDissipateIdleSeconds = 1.0e9;

        World changed = World::generate(topology, 0x79ULL, config);
        changed.galaxies().resize(1);
        Galaxy &galaxy = changed.galaxies().front();
        galaxy.stars.clear();
        galaxy.center = {1500.0, 900.0};
        galaxy.velocity = {};
        galaxy.radius = 2000.0;
        galaxy.central.type = CentralMassType::DenseCore;
        galaxy.central.mass = 300.0;
        galaxy.central.position = galaxy.center;
        Star star;
        star.id = 901;
        star.mass = 2.0;
        star.position = {1500.0, 1050.0};
        galaxy.stars.push_back(star);
        const std::uint64_t coreId = galaxy.central.id;

        const Nebula &cloud = changed.nebulae().front();
        BlackHole dustHole;
        dustHole.id = 801;
        dustHole.mass = cloud.radius * 0.5;
        dustHole.position = cloud.position;
        dustHole.hostGalaxyId = galaxy.id;
        dustHole.originGalaxyId = galaxy.id;
        changed.blackHoles().push_back(dustHole);

        BlackHole coreHole;
        coreHole.id = 802;
        coreHole.mass = 5.0;
        coreHole.position = {1480.0, 900.0};
        coreHole.velocity = {2400.0, 0.0};
        coreHole.hostGalaxyId = galaxy.id;
        coreHole.originGalaxyId = galaxy.id;
        changed.blackHoles().push_back(coreHole);

        gc::SimulationHost changedHost(changed);
        changedHost.publish(0.0);
        changed.step();
        changedHost.stepOnce();
        const gc::PublishFrame after = changedHost.publish(1.0 / 30.0);
        CHECK(changed.denseCoresConsumed() == 1);
        CHECK(changed.dustCaptured() > 0.0);
        CHECK(changed.nebulae().front().dust > 0.0);

        bool coreTombstoned = false;
        for (const QVariant &entry : after.changed) {
            const QVariantMap map = entry.toMap();
            if (map.value(QStringLiteral("id")).toString()
                    == QString::number(coreId)
                && map.value(QStringLiteral("removed")).toBool()
                && map.value(QStringLiteral("kind")).toString() == QStringLiteral("central")) {
                coreTombstoned = true;
            }
        }
        CHECK(coreTombstoned);

        const RenderFrame changedView = buildViewModel(changed);
        QVariantList changedViewerList;
        for (const RenderObject &object : changedView.objects)
            changedViewerList.push_back(gc::objectToMap(object));
        for (const RenderObject &cloud : changedView.clouds)
            changedViewerList.push_back(gc::objectToMap(cloud));
        CHECK(changedViewerList.size() == after.all.size());
        for (int i = 0; i < changedViewerList.size() && i < after.all.size(); ++i)
            CHECK(changedViewerList[i].toMap() == after.all[i].toMap());
    }

    return gctest::report("viewer-publisher-parity");
}
