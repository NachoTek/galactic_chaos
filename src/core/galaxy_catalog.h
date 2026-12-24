// Curated catalog of famous real galaxies used as scene anchors.
//
// Only name, type/morphology, size and colour character are taken from the real
// object. Sky position and orientation are deliberately not preserved: the
// wallpaper composes its own scene, so anchors are placed like any other
// galaxy.
#pragma once

#include "core/galaxy.h"

#include <vector>

namespace galactic {

struct GalaxyArchetype {
    const char *name;
    GalaxyMorphology morphology;
    GalaxyColor color;
    CentralMassType centralType;
    double sizeFactor;         // radius relative to the nominal galaxy radius
    double centralMassFactor;  // mass relative to a procedural central mass
};

// The anchor set. Ordered; generation consumes them in this order.
const std::vector<GalaxyArchetype> &galaxyAnchors();
const std::vector<GalaxyArchetype> &galaxySurveyAnchors();

} // namespace galactic
