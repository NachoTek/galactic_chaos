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

// Observable shape character of a galaxy. Anchors carry the morphology of the
// real object they represent; fillers are drawn from a plausible mix.
enum class GalaxyMorphology : std::uint8_t {
    Spiral = 0,
    BarredSpiral = 1,
    Elliptical = 2,
    Irregular = 3,
    Lenticular = 4,
    Dwarf = 5,
};

const char *galaxyMorphologyName(GalaxyMorphology morphology);

// Broad colour character, mostly driven by the stellar population: blue-white
// for actively star-forming disks and irregulars, yellow/red for old
// ellipticals and lenticulars.
enum class GalaxyColor : std::uint8_t {
    BlueWhite = 0,
    White = 1,
    YellowWhite = 2,
    OrangeRed = 3,
};

const char *galaxyColorName(GalaxyColor color);
// Linear-ish RGB 0..1 for the colour character.
void galaxyColorRgb(GalaxyColor color, double &r, double &g, double &b);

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
    // Human-readable identity. Real anchors carry their famous name; procedural
    // fillers carry a generated designation.
    std::string name;
    GalaxyMorphology morphology = GalaxyMorphology::Irregular;
    GalaxyColor color = GalaxyColor::White;
    // True when this galaxy was placed from the curated anchor catalog.
    bool anchor = false;
};

} // namespace galactic
