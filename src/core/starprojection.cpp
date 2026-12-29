#include "core/starprojection.h"
#include "core/world.h"

#include <algorithm>
#include <cmath>

namespace galactic {
namespace {

double inclinationStrength(const World &world, const Galaxy &galaxy)
{
    const double settle = galaxy.lastEncounterTick == 0
        ? 1.0
        : std::min(1.0, double(world.tick() - galaxy.lastEncounterTick) / 600.0);
    double strength = settle * settle * (3.0 - 2.0 * settle);
    for (const Galaxy &other : world.galaxies()) {
        if (other.id == galaxy.id) {
            continue;
        }
        const double span = std::max(1.0, galaxy.radius + other.radius);
        const double separation = (other.center - galaxy.center).length() / span;
        // Release the visual projection as hosts approach. Both swarms render
        // in the same plane where capture or a merger can change ownership.
        const double start = std::max(1.0, world.config().galaxyEncounterRadiusFactor);
        const double t = std::clamp((separation - start) / 0.65, 0.0, 1.0);
        strength = std::min(strength, t * t * (3.0 - 2.0 * t));
    }
    return strength;
}

} // namespace

std::vector<ProjectionHorizon> projectionHorizons(const World &world)
{
    std::vector<ProjectionHorizon> targets;
    const auto append = [&](Vec2 position, double mass) {
        const double radius = blackHoleHorizonRadius(mass, world.config());
        if (mass > 0.0 && radius > 0.0)
            targets.push_back({position, mass, radius});
    };
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type == CentralMassType::BlackHole)
            append(galaxy.central.position, galaxy.central.mass);
    }
    for (const BlackHole &hole : world.blackHoles())
        append(hole.position, hole.mass);
    return targets;
}

StarProjection::StarProjection(const World &world, const Galaxy &galaxy)
    : center_(galaxy.center), radius_(std::max(galaxy.radius, 1e-9))
{
    strength = world.config().visualPrototype ? inclinationStrength(world, galaxy) : 0.0;
    angle = double(galaxy.id % 97) * 2.399963;
    minorAxis_ = {-std::sin(angle), std::cos(angle)};
    double inclination = 0.08 + 0.60 * double((galaxy.id * 37) % 79) / 78.0;
    if (galaxy.morphology == GalaxyMorphology::Elliptical) {
        inclination *= 0.35;
    } else if (galaxy.morphology == GalaxyMorphology::Lenticular) {
        inclination = std::max(inclination, 0.70);
    }
    flattening = inclination * strength;
}

Vec2 StarProjection::position(Vec2 physical, const std::vector<ProjectionHorizon> &horizons) const
{
    Vec2 projected = physical;
    if (flattening > 0.0) {
        const Vec2 offset = physical - center_;
        const double outerFade = std::clamp(2.0 - offset.length() / radius_, 0.0, 1.0);
        projected -= minorAxis_ * (offset.dot(minorAxis_) * flattening * outerFade);
    }

    // Keep the projected position outside any horizon that the Star has yet
    // to enter physically.
    for (const ProjectionHorizon &target : horizons) {
        const Vec2 drawDelta = projected - target.position;
        if (drawDelta.lengthSquared() >= target.radius * target.radius)
            continue;
        const Vec2 physicalDelta = physical - target.position;
        const double physicalDistance = physicalDelta.length();
        const double drawDistance = drawDelta.length();
        if (drawDistance < physicalDistance && physicalDistance > 1e-12) {
            const Vec2 direction = drawDistance > 1e-12
                ? drawDelta / drawDistance
                : physicalDelta / physicalDistance;
            projected = target.position + direction * physicalDistance;
        }
    }
    return projected;
}

} // namespace galactic
