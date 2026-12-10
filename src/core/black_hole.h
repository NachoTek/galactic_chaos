// Black holes: the massive objects that form inside galaxies, feed on stars,
// grow when feeding, shrink when idle, drift through the World and consume the
// galaxies they reach (#8, #9).
//
// A black hole is a World-level object, not a galaxy and not a visual cloud. It
// remembers the galaxy that made it (its origin) and the galaxy whose swarm it
// currently sits in (its host), so it never swallows the galaxy it was born in
// but can capture and consume any other galaxy whose core it reaches.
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
};

} // namespace galactic
