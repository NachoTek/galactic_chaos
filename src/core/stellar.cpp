#include "core/stellar.h"

#include <algorithm>
#include <cmath>

namespace galactic {

double stellarEvolutionLifetime(const Star &star)
{
    if (star.neutronStar)
        return 0.0;
    if (star.lifeExpectancy > 0.0)
        return star.lifeExpectancy;
    if (star.mass < kRedDwarfUpperMass)
        return 0.0;
    return std::max(1900.0, 14000.0 / (star.mass * star.mass));
}

StellarProperties stellarProperties(const Star &star)
{
    constexpr double solarTemperature = 5772.0;
    if (star.neutronStar) {
        constexpr double radius = 0.000017; // approximately 12 km
        const double temperature = 50000.0 + 250000.0 / (1.0 + star.age / 600.0);
        const double relativeTemperature = temperature / solarTemperature;
        const double square = relativeTemperature * relativeTemperature;
        return {StellarClass::NeutronStar, StellarStage::Cooling, radius,
                radius * radius * square * square, temperature};
    }
    const double lifetime = stellarEvolutionLifetime(star);
    const double whiteDwarfSince = star.whiteDwarfSince > 0.0 ? star.whiteDwarfSince
        : star.lifeExpectancy == 0.0 && lifetime > 0.0 && star.age >= lifetime ? lifetime : 0.0;
    if (whiteDwarfSince > 0.0) {
        constexpr double remnantRadius = 0.013;
        const double coolingAge = star.age - whiteDwarfSince;
        const double remnantTemperature = 5200.0 + 20800.0 / (1.0 + coolingAge / 1200.0);
        const double relativeTemperature = remnantTemperature / solarTemperature;
        const double square = relativeTemperature * relativeTemperature;
        return {StellarClass::WhiteDwarf, StellarStage::Cooling, remnantRadius,
                remnantRadius * remnantRadius * square * square, remnantTemperature};
    }
    if (star.mass < kHydrogenBurningMass) {
        const double massFraction = std::clamp(star.mass / kHydrogenBurningMass, 0.0, 1.0);
        const double temperature = 650.0
            + (850.0 + 1250.0 * massFraction) / (1.0 + star.age / 700.0);
        const double relativeTemperature = temperature / solarTemperature;
        const double square = relativeTemperature * relativeTemperature;
        return {StellarClass::BrownDwarf, StellarStage::Cooling, 0.1,
                0.01 * square * square, temperature};
    }

    const bool massive = star.lifeExpectancy > 0.0;
    const bool redDwarf = !massive && star.mass < kRedDwarfUpperMass;
    const StellarClass stellarClass = massive ? StellarClass::Massive
        : redDwarf ? StellarClass::RedDwarf : StellarClass::SunLike;
    const double sqrtMass = std::sqrt(star.mass);
    double radius = sqrtMass * std::sqrt(sqrtMass);
    double temperature = redDwarf ? 2500.0 + 2300.0 * star.mass
        : massive ? std::clamp(9200.0 * sqrtMass, 10000.0, 48000.0)
                  : std::clamp(solarTemperature * sqrtMass, 4000.0, 18000.0);

    StellarStage stage = StellarStage::MainSequence;
    if (!redDwarf) {
        const double progress = star.age / lifetime;
        constexpr double giantOnset = 0.86;
        if (progress >= giantOnset) {
            stage = massive ? StellarStage::Supergiant : StellarStage::Giant;
            const double expansion = std::clamp((progress - giantOnset) / (1.0 - giantOnset), 0.0, 1.0);
            const double growth = expansion * expansion * (3.0 - 2.0 * expansion);
            radius *= 1.0 + (massive ? 26.0 : 16.0) * growth;
            const double evolvedTemperature = massive ? 4500.0 : 3750.0;
            temperature += (evolvedTemperature - temperature) * growth;
        }
    }
    const double relativeTemperature = temperature / solarTemperature;
    const double square = relativeTemperature * relativeTemperature;
    return {stellarClass, stage, radius, radius * radius * square * square, temperature};
}

const char *stellarClassName(StellarClass stellarClass)
{
    switch (stellarClass) {
    case StellarClass::BrownDwarf: return "Brown dwarf";
    case StellarClass::RedDwarf: return "Red dwarf";
    case StellarClass::SunLike: return "Sun-like";
    case StellarClass::Massive: return "Massive star";
    case StellarClass::WhiteDwarf: return "White dwarf";
    case StellarClass::NeutronStar: return "Neutron star";
    }
    return "";
}

const char *stellarStageName(StellarStage stage)
{
    switch (stage) {
    case StellarStage::Cooling: return "Cooling";
    case StellarStage::MainSequence: return "Main sequence";
    case StellarStage::Giant: return "Giant";
    case StellarStage::Supergiant: return "Supergiant";
    }
    return "";
}

} // namespace galactic
