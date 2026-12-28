// Black holes: the massive objects that form inside galaxies, feed on stars,
// grow when feeding, shrink when idle and drift through the World (#8, #9).
//
// A black hole is a World-level object, not a galaxy and not a visual cloud. It
// remembers the galaxy that made it (its origin) and the galaxy whose swarm it
// currently sits in (its host). Capture is local: Stars, dense cores and Nebula
// dust are consumed only where they cross its event horizon (#78, #79), so a
// galaxy whose core is consumed leaves its surviving swarm behind.
#pragma once

#include "core/vec2.h"

#include <cstdint>

namespace galactic {

struct BlackHole {
    std::uint64_t id = 0;
    double mass = 0.0; // always > 0
    Vec2 position;
    Vec2 velocity;
    // Galaxy whose swarm the black hole currently sits inside; 0 when free.
    std::uint64_t hostGalaxyId = 0;
    // Galaxy the black hole formed in. It feeds on that galaxy's stars but
    // never swallows it whole.
    std::uint64_t originGalaxyId = 0;
    double age = 0.0;              // seconds since formation
    double secondsSinceMeal = 0.0; // resets whenever the hole feeds
    std::uint64_t consumedStars = 0;
    std::uint64_t consumedGalaxies = 0;
    std::uint64_t consumedCores = 0;
    double consumedDust = 0.0;
};

} // namespace galactic
