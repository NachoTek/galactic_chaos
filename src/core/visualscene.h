#pragma once

#include "core/world.h"

#include <algorithm>
#include <string_view>

namespace galactic {

inline constexpr int kMaxVisualDensity = 1200;
inline constexpr int kDefaultVisualDensity = 1200;
inline constexpr int kNativeStarDensity = 64;

// The retired scripted Passage, Merger, Starburst and Starburst-poor presets
// are no longer part of production. Survey is the only normal Viewer,
// WorldService and performance-probe scene; ordinary seeded Survey Runs cover
// encounters, mergers, Starbursts and dust-poor cases at exact Ticks.
enum class VisualScene { Survey };

struct VisualSceneSettings {
    int density = kDefaultVisualDensity;
    VisualScene scene = VisualScene::Survey;
    WorldConfig config;
};

inline bool parseVisualScene(std::string_view name, VisualScene &scene)
{
    if (name == "survey") {
        scene = VisualScene::Survey;
        return true;
    }
    return false;
}

// The Viewer, WorldService and performance probe share the seeded Survey scene.
inline World makeVisualWorld(const WorldGeometry &geometry, std::uint64_t seed,
                             int densityMultiplier, VisualScene scene, WorldConfig config = {})
{
    (void)scene;
    config.visualPrototype = true;
    config.density.maxStars = 84000;
    config.density.starsPerLogicalPixelSquared *= densityMultiplier;
    // Survey's native density packs tens of thousands of stars into a few
    // projected swarms. A visible sprite is a glow, not the collision
    // radius of a star: at that density a pixel-scale contact radius would
    // merge most of the field in the opening seconds. Calibrate the tiny
    // physical contact radius against the reference density so collisions
    // stay rare but real as density changes.
    if (densityMultiplier >= kNativeStarDensity) {
        const double ratio = double(kDefaultVisualDensity)
            / double(std::max(densityMultiplier, 1));
        const double contact = 2.0e-5 * (ratio < 1.0 ? 1.0 : ratio);
        config.starContactRadiusScale = contact;
        config.starContactRadiusMin = contact;
    }
    return World::generate(geometry, seed, config);
}

inline World makeVisualWorld(const Topology &topology, std::uint64_t seed,
                             int densityMultiplier, VisualScene scene, WorldConfig config = {})
{
    return makeVisualWorld(topology.worldGeometry(), seed, densityMultiplier, scene, config);
}

} // namespace galactic
