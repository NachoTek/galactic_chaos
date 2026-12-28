#pragma once

#include "core/world.h"

#include <algorithm>
#include <string_view>

namespace galactic {

inline constexpr int kMaxVisualDensity = 1200;
inline constexpr int kDefaultVisualDensity = 1200;
inline constexpr int kNativeStarDensity = 64;

enum class VisualScene { Survey, Passage, Merger, Starburst, StarburstPoor };

struct VisualSceneSettings {
    int density = kDefaultVisualDensity;
    VisualScene scene = VisualScene::Survey;
    WorldConfig config;
};

inline bool parseVisualScene(std::string_view name, VisualScene &scene)
{
    if (name == "survey") {
        scene = VisualScene::Survey;
    } else if (name == "passage") {
        scene = VisualScene::Passage;
    } else if (name == "merger") {
        scene = VisualScene::Merger;
    } else if (name == "starburst") {
        scene = VisualScene::Starburst;
    } else if (name == "starburst-poor") {
        scene = VisualScene::StarburstPoor;
    } else {
        return false;
    }
    return true;
}

// The Viewer, WorldService and performance probe share these seeded scenes.
inline World makeVisualWorld(const WorldGeometry &geometry, std::uint64_t seed,
                             int densityMultiplier, VisualScene scene, WorldConfig config = {})
{
    config.visualPrototype = true;
    config.density.maxStars = 84000;
    config.density.starsPerLogicalPixelSquared *= densityMultiplier;
    if (scene == VisualScene::Survey || !geometry.isValid()) {
        // Survey's native density packs tens of thousands of stars into a few
        // projected swarms. A visible sprite is a glow, not the collision
        // radius of a star: at that density a pixel-scale contact radius would
        // merge most of the field in the opening seconds. Calibrate the tiny
        // physical contact radius against the reference density so collisions
        // stay rare but real as density changes.
        if (scene == VisualScene::Survey && densityMultiplier >= kNativeStarDensity) {
            const double ratio = double(kDefaultVisualDensity)
                / double(std::max(densityMultiplier, 1));
            const double contact = 2.0e-5 * (ratio < 1.0 ? 1.0 : ratio);
            config.starContactRadiusScale = contact;
            config.starContactRadiusMin = contact;
        }
        return World::generate(geometry, seed, config);
    }

    config.density.galaxiesPerLogicalPixelSquared = 2.0 / geometry.coveredArea;
    config.density.starsPerLogicalPixelSquared =
        std::max(40.0, 35.0 * densityMultiplier) / geometry.coveredArea;
    const bool merger = scene == VisualScene::Merger;
    const bool starburstDemo = scene == VisualScene::Starburst || scene == VisualScene::StarburstPoor;
    const WorldBounds bounds = geometry.bounds;
    const Vec2 midpoint{(bounds.minX + bounds.maxX) * 0.5, (bounds.minY + bounds.maxY) * 0.5};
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
            scene == VisualScene::StarburstPoor ? 32.0 / geometry.coveredArea : 1.0 / 2000.0;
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

inline World makeVisualWorld(const Topology &topology, std::uint64_t seed,
                             int densityMultiplier, VisualScene scene, WorldConfig config = {})
{
    return makeVisualWorld(topology.worldGeometry(), seed, densityMultiplier, scene, config);
}

} // namespace galactic
