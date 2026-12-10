#include "core/galaxy_catalog.h"

namespace galactic {

namespace {

// Real character only. Sizes are relative: Andromeda and Sombrero are large,
// the Magellanic Clouds are small irregular dwarfs.
const std::vector<GalaxyArchetype> kAnchors = {
    {"Andromeda (M31)", GalaxyMorphology::Spiral, GalaxyColor::White, CentralMassType::BlackHole, 1.85, 2.4},
    {"Triangulum (M33)", GalaxyMorphology::Spiral, GalaxyColor::BlueWhite, CentralMassType::DenseCore, 1.10, 0.9},
    {"Large Magellanic Cloud", GalaxyMorphology::Irregular, GalaxyColor::BlueWhite, CentralMassType::DenseCore, 0.95, 0.7},
    {"Small Magellanic Cloud", GalaxyMorphology::Irregular, GalaxyColor::BlueWhite, CentralMassType::DenseCore, 0.60, 0.45},
    {"Sombrero (M104)", GalaxyMorphology::Lenticular, GalaxyColor::YellowWhite, CentralMassType::BlackHole, 1.55, 2.8},
    {"Whirlpool (M51)", GalaxyMorphology::Spiral, GalaxyColor::White, CentralMassType::DenseCore, 1.30, 1.3},
};

} // namespace

const std::vector<GalaxyArchetype> &galaxyAnchors()
{
    return kAnchors;
}

} // namespace galactic
