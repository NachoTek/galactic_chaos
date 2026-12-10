#include "core/world_sizing.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace galactic {

WorldSizing computeWorldSizing(const Topology &topology, const DensityConfig &config)
{
    WorldSizing sizing;
    if (!topology.isValid()) {
        return sizing;
    }

    sizing.bounds = topology.bounds();
    sizing.density = config.starsPerLogicalPixelSquared;

    // Population scales with the display area a user actually sees. The World
    // extents stay the bounding rectangle (gaps preserved for traversal), but
    // a gap must not inflate the expected object count (#23).
    const double area = topology.coveredArea();
    sizing.coveredArea = area;
    if (area <= 0.0) {
        return sizing;
    }

    // Expected star count scales linearly with World area at constant density.
    const double rawStars = area * config.starsPerLogicalPixelSquared;
    sizing.expectedStars = static_cast<std::uint64_t>(std::llround(rawStars));
    sizing.expectedStars = std::min(sizing.expectedStars, config.maxStars);
    sizing.expectedStars = std::max<std::uint64_t>(sizing.expectedStars, 1);

    const double rawGalaxies = area * config.galaxiesPerLogicalPixelSquared;
    sizing.expectedGalaxies = static_cast<std::uint64_t>(std::llround(rawGalaxies));
    sizing.expectedGalaxies = std::max<std::uint64_t>(sizing.expectedGalaxies, 1);
    // Do not create more galaxies than the star budget can populate.
    const std::uint64_t maxByStars = std::max<std::uint64_t>(sizing.expectedStars / config.minStarsPerGalaxy, 1);
    sizing.expectedGalaxies = std::min(sizing.expectedGalaxies, maxByStars);
    sizing.expectedGalaxies = std::min<std::uint64_t>(sizing.expectedGalaxies, sizing.expectedStars);

    // Nominal galaxy radius: a fixed fraction of the World's shorter side, so a
    // swarm remains visible on any arrangement while staying inside the World.
    sizing.galaxyRadius = 0.08 * std::min(sizing.bounds.width(), sizing.bounds.height());

    return sizing;
}

} // namespace galactic
