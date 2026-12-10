// Galaxy swarm, star and central-mass model.
//
// A Galaxy is a swarm of Stars held together by exactly one CentralMass. Stars
// are the units of the scene; the galaxy is not a single body.
#pragma once

#include "core/vec2.h"

#include <cstdint>
#include <string>
#include <vector>

namespace galactic {

// The central mass type varies per galaxy. The concrete behaviour of each type
// (feeding, shrinking, drifting) lands in later tickets; here the type is a
// stable, seeded property of the galaxy.
enum class CentralMassType : std::uint8_t {
    DenseCore = 0,
    BlackHole = 1,
    NeutronRemnant = 2,
};

const char *centralMassTypeName(CentralMassType type);

struct Star {
    std::uint64_t id = 0;
    double mass = 0.0;  // always > 0
    double age = 0.0;   // seconds since formation, always >= 0
    Vec2 position;
    Vec2 velocity;
    bool supernovaEmitted = false;
};

struct CentralMass {
    std::uint64_t id = 0;
    CentralMassType type = CentralMassType::DenseCore;
    double mass = 0.0;
    Vec2 position;
};

struct Galaxy {
    std::uint64_t id = 0;
    Vec2 center;
    double radius = 0.0;   // nominal swarm radius in logical pixels
    CentralMass central;
    std::vector<Star> stars;
};

} // namespace galactic
