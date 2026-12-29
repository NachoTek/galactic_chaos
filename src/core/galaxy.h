// Galaxy swarm, star and central-mass model.
//
// A Galaxy is a swarm of Stars held together by exactly one CentralMass. Stars
// are the units of the scene; the galaxy is not a single body.
#pragma once

#include "core/vec2.h"

#include <array>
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
    // The dense core crossed a black hole horizon and was consumed (#79).
    // The Galaxy remains as a surviving, individually simulated swarm.
    Consumed = 3,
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
    // Age at which a massive star ends its life. 0 means the star is not
    // massive enough ever to go supernova. Derived from mass, so the trigger
    // depends on both age and size.
    double lifeExpectancy = 0.0;
    // Once tides alter a white dwarf's mass, cool from the original endpoint.
    double whiteDwarfSince = 0.0;
    // The sampled diffuse light travels with the Star through a change of host.
    float diffuseHostRadius = 0.0f;
    float diffuseRadialFraction = 0.0f;
    GalaxyMorphology diffuseMorphology = GalaxyMorphology::Dwarf;
    bool supernovaEmitted = false;
    // A galaxy encounter flung this star out of its orbit. Set once so the
    // encounter can report it exactly once (#10).
    bool flung = false;
    bool bornInStarburst = false;
    bool neutronStar = false;
};

struct CentralMass {
    std::uint64_t id = 0;
    CentralMassType type = CentralMassType::DenseCore;
    double mass = 0.0;
    Vec2 position;
};

// Ejecta left by a supernova. They fade over their lifetime and
// never adds anything back to the finite cosmic-dust budget.
struct SupernovaRemnant {
    static constexpr std::size_t sectorCount = 12;
    std::uint64_t id = 0;
    // Physical World position and orbital velocity at/after collapse. In a
    // physical (Survey) Run velocity is inertial; otherwise it is relative to
    // the host Galaxy's bulk motion, matching Star. Rendering applies the
    // host Galaxy's World-to-display StarProjection at each Frame.
    Vec2 position;
    Vec2 velocity;
    double radius = 0.0;   // characteristic ejecta scale in logical pixels
    double age = 0.0;      // seconds since the supernova
    double lifetime = 0.0; // seconds until it fades away
    double explosionEnergy = 0.0; // relative to collapse at the minimum progenitor mass
    double ejectedMass = 0.0;      // solar masses, outside the star-forming dust budget
    double blastRadius = 0.0;     // effective kick range in World units
    // First material encounter in each angular sector. Zero is unlit;
    // lit sectors store one plus the age in seconds at contact.
    std::array<double, sectorCount> ignition{};

    bool alive() const { return age < lifetime; }
    double brightness() const
    {
        if (lifetime <= 0.0) {
            return 0.0;
        }
        const double t = age / lifetime;
        return t >= 1.0 ? 0.0 : 1.0 - t;
    }
};

struct Galaxy {
    std::uint64_t id = 0;
    Vec2 center;
    // Bulk motion of the whole swarm through the World (#10). Central mass and
    // stars move with it; 0 at rest.
    Vec2 velocity;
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
    // Most recent tick at which this swarm was inside an encounter zone.
    std::uint64_t lastEncounterTick = 0;
    // Supernova dust clouds currently fading inside this galaxy.
    std::vector<SupernovaRemnant> remnants;
};

} // namespace galactic
