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

// A five-Galaxy Viewer survey shows the major shapes side by side.
const std::vector<GalaxyArchetype> kSurveyAnchors = {
    kAnchors[0],
    {"NGC 1300", GalaxyMorphology::BarredSpiral, GalaxyColor::BlueWhite, CentralMassType::DenseCore, 1.38, 1.2},
    {"Messier 49", GalaxyMorphology::Elliptical, GalaxyColor::YellowWhite, CentralMassType::BlackHole, 1.25, 1.9},
    kAnchors[2],
    kAnchors[4],
    kAnchors[1],
    kAnchors[3],
    kAnchors[5],
};

} // namespace

const std::vector<GalaxyArchetype> &galaxyAnchors()
{
    return kAnchors;
}

const std::vector<GalaxyArchetype> &galaxySurveyAnchors()
{
    return kSurveyAnchors;
}

} // namespace galactic
