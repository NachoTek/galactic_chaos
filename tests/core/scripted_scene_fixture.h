// Test-only fixtures preserving the retired scripted visual scenes.
//
// Production Viewer, WorldService and FrameProbe now accept only the Survey
// scene. Controlled core tests still need this old scripted placement and
// suppression setup for independent unit coverage, so it lives here rather
// than in the shipped visual-scene API.
#pragma once

#include "core/visualscene.h"
#include "core/world.h"

#include <algorithm>
#include <cstdint>

namespace gc_fixture {

enum class ScriptedScene { Passage, Merger, Starburst, StarburstPoor };

inline galactic::World makeScriptedWorld(const galactic::WorldGeometry &geometry,
                                         std::uint64_t seed, int densityMultiplier,
                                         ScriptedScene scene,
                                         galactic::WorldConfig config = {})
{
    using namespace galactic;
    config.visualPrototype = true;
    config.density.maxStars = 84000;
    config.density.starsPerLogicalPixelSquared *= densityMultiplier;
    config.density.galaxiesPerLogicalPixelSquared = 2.0 / geometry.coveredArea;
    config.density.starsPerLogicalPixelSquared =
        std::max(40.0, 35.0 * densityMultiplier) / geometry.coveredArea;
    const bool merger = scene == ScriptedScene::Merger;
    const bool starburstDemo = scene == ScriptedScene::Starburst
        || scene == ScriptedScene::StarburstPoor;
    const WorldBounds bounds = geometry.bounds;
    const Vec2 midpoint{(bounds.minX + bounds.maxX) * 0.5,
                        (bounds.minY + bounds.maxY) * 0.5};
    config.galaxyMergeRadiusFactor = merger ? 0.40 : 0.0;
    config.enableBlackHoles = false;
    config.enableStarMergers = false;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.dust.starburstIntervalSeconds = starburstDemo ? 0.06 : 0.0;
    if (starburstDemo) {
        // Identical passage geometry and Nebula locations in both cases.
        config.dust.minNebulae = 2;
        config.dust.maxNebulae = 2;
        // Put the birth sites between the bright arms at closest passage.
        const double offset = 0.035 * std::min(bounds.width(), bounds.height());
        config.dust.nebulaFocus = midpoint - Vec2{offset, 0.0};
        config.dust.starFormationDustCost = 3.0;
        config.dust.dustPerLogicalPixelSquared =
            scene == ScriptedScene::StarburstPoor ? 32.0 / geometry.coveredArea : 1.0 / 2000.0;
    }
    World world = World::generate(geometry, seed, config);

    const double radius = world.sizing().galaxyRadius;
    for (std::size_t i = 0; i < world.galaxies().size(); ++i) {
        Galaxy &galaxy = world.galaxies()[i];
        const double side = i == 0 ? -1.0 : 1.0;
        const double impact = merger ? 0.035 : 0.45;
        const Vec2 center = midpoint + Vec2{side * radius * 2.25, side * radius * impact};
        const Vec2 shift = center - galaxy.center;
        galaxy.center = center;
        galaxy.central.position = center;
        const double speed = merger
            ? 0.055 : (densityMultiplier >= kNativeStarDensity ? 0.31 : 0.12);
        galaxy.velocity = Vec2{-side * radius * speed, 0.0};
        for (Star &star : galaxy.stars) {
            star.position += shift;
            star.velocity += galaxy.velocity;
        }
    }
    return world;
}

inline galactic::World makeScriptedWorld(const galactic::Topology &topology,
                                         std::uint64_t seed, int densityMultiplier,
                                         ScriptedScene scene,
                                         galactic::WorldConfig config = {})
{
    return makeScriptedWorld(topology.worldGeometry(), seed, densityMultiplier, scene, config);
}

} // namespace gc_fixture
