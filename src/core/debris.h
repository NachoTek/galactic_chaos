// Tidally stripped matter (#81).
//
// A close pass outside a black hole's event horizon can remove outer material
// from a Star or dense core. The removed mass becomes a Debris piece whose
// motion is simulated separately: it can escape or cross a horizon later,
// where its mass is credited to the black hole. Debris is matter, not cosmic
// dust, and never enters the star-forming dust budget.
#pragma once

#include "core/vec2.h"

#include <cstdint>

namespace galactic {

struct Debris {
    std::uint64_t id = 0;
    // Star or central-mass id whose envelope produced this piece.
    std::uint64_t sourceId = 0;
    double mass = 0.0; // always > 0
    Vec2 position;
    Vec2 velocity;
    double radius = 0.0;   // drawn radius in World (logical) units
    double age = 0.0;      // seconds since stripping
    double lifetime = 0.0; // seconds until it fades; <= 0 keeps it until escape
};

} // namespace galactic
