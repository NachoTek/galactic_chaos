#pragma once

#include "core/vec2.h"

#include <vector>

namespace galactic {

struct Galaxy;
class World;

struct ProjectionHorizon {
    Vec2 position;
    double mass = 0.0;
    double radius = 0.0;
};

std::vector<ProjectionHorizon> projectionHorizons(const World &world);

// The Star's World-space draw position, shared by the renderer and fronts.
struct StarProjection {
    StarProjection(const World &world, const Galaxy &galaxy);
    Vec2 position(Vec2 physical, const std::vector<ProjectionHorizon> &horizons) const;

    double strength = 0.0;
    double angle = 0.0;
    double flattening = 0.0;

private:
    Vec2 center_;
    Vec2 minorAxis_;
    double radius_;
};

} // namespace galactic
