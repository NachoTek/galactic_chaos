#pragma once

#include "core/galaxy.h"

namespace galactic {

inline constexpr double kHydrogenBurningMass = 0.075;
inline constexpr double kRedDwarfUpperMass = 0.65;

enum class StellarClass { BrownDwarf, RedDwarf, SunLike, Massive, WhiteDwarf, NeutronStar };
enum class StellarStage { Cooling, MainSequence, Giant, Supergiant };

struct StellarProperties {
    StellarClass stellarClass;
    StellarStage stage;
    double radius;      // Solar radii
    double luminosity;  // Solar luminosities
    double temperature; // Kelvin
};

// Total time before a finite-lived star leaves its luminous evolutionary
// path. Dwarfs with no such transition on the simulation timescale return 0.
double stellarEvolutionLifetime(const Star &star);
StellarProperties stellarProperties(const Star &star);
const char *stellarClassName(StellarClass stellarClass);
const char *stellarStageName(StellarStage stage);

} // namespace galactic
