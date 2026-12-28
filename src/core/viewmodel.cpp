#include "core/viewmodel.h"

#include <algorithm>
#include <cmath>

namespace galactic {

namespace {

struct HoleTarget {
    Vec2 position;
    double mass = 0.0;
};

std::vector<HoleTarget> blackHoleTargets(const World &world)
{
    std::vector<HoleTarget> targets;
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type != CentralMassType::BlackHole || !(galaxy.central.mass > 0.0)) {
            continue;
        }
        if (!(blackHoleHorizonRadius(galaxy.central.mass, world.config()) > 0.0)) {
            continue;
        }
        targets.push_back(HoleTarget{galaxy.central.position, galaxy.central.mass});
    }
    for (const BlackHole &hole : world.blackHoles()) {
        if (!(hole.mass > 0.0)
            || !(blackHoleHorizonRadius(hole.mass, world.config()) > 0.0)) {
            continue;
        }
        targets.push_back(HoleTarget{hole.position, hole.mass});
    }
    return targets;
}

// #82: project the local tidal field onto the drawn body. The physical
// ratio uses the same body size and self-binding as tidal stripping (#81);
// the long axis points from the drawn position toward the attracting hole,
// and both stretch and narrowing increase monotonically with the ratio.
void applyTidalDeformation(RenderObject &body, const World &world,
                           const std::vector<HoleTarget> &targets,
                           const Vec2 &physicalPosition, double mass,
                           double physicalRadius)
{
    if (targets.empty() || !(mass > 1e-12) || !(physicalRadius > 0.0)) {
        return;
    }
    const WorldConfig &config = world.config();
    const double strength = std::max(config.tidalStrippingStrength, 0.0);
    const double binding = std::max(config.tidalSelfBinding, 1e-9);
    if (!(strength > 0.0)) {
        return;
    }
    const double start = std::max(config.tidalDeformationStartRatio, 0.0);
    const double half = std::max(config.tidalDeformationHalfRatio, 1e-9);
    const double maxStretch = std::max(config.tidalDeformationMaxStretch, 1.0);
    const double minNarrow = std::clamp(config.tidalDeformationMinNarrow, 0.05, 1.0);
    if (!(maxStretch > 1.0) && !(minNarrow < 1.0)) {
        return;
    }

    const double bodyFactor =
        strength * physicalRadius * physicalRadius * physicalRadius / (mass * binding);
    const HoleTarget *best = nullptr;
    double bestRatio = start;
    for (const HoleTarget &target : targets) {
        if (!(target.mass > 0.0)) {
            continue;
        }
        const double distance = (target.position - physicalPosition).length();
        const double clamped = std::max(distance, 1e-9);
        const double ratio = bodyFactor * target.mass / (clamped * clamped * clamped);
        if (!(ratio > bestRatio) || !std::isfinite(ratio)) {
            continue;
        }
        bestRatio = ratio;
        best = &target;
    }
    if (best == nullptr) {
        return;
    }
    const double excess = bestRatio - start;
    const double response = excess > 0.0 ? excess / (excess + half) : 0.0;
    const double stretch = 1.0 + (maxStretch - 1.0) * response;
    const double narrow = 1.0 - (1.0 - minNarrow) * response;
    if (!(stretch > 1.0 + 1e-12) && !(narrow < 1.0 - 1e-12)) {
        return;
    }
    Vec2 axis = best->position - Vec2{body.x, body.y};
    if (!(axis.lengthSquared() > 1e-18)) {
        axis = best->position - physicalPosition;
    }
    if (!(axis.lengthSquared() > 1e-18)) {
        axis = Vec2{1.0, 0.0};
    }
    body.stretch = stretch;
    body.narrow = narrow;
    body.stretchAngle = std::atan2(axis.y, axis.x);
}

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

// The toy mass and lifetime are proxies for stellar populations. Keep the
// display colors near white, with warm older populations and blue-white hot
// stars, as seen in visible-light Hubble imagery.
double populationWarmth(GalaxyColor color, GalaxyMorphology morphology)
{
    double warmth = 0.0;
    switch (color) {
    case GalaxyColor::BlueWhite: warmth = -0.10; break;
    case GalaxyColor::White: break;
    case GalaxyColor::YellowWhite: warmth = 0.10; break;
    case GalaxyColor::OrangeRed: warmth = 0.21; break;
    }
    if (morphology == GalaxyMorphology::Elliptical) {
        warmth += 0.25;
    } else if (morphology == GalaxyMorphology::Lenticular) {
        warmth += 0.19;
    }
    return warmth;
}

void colorStarlight(RenderObject &body, const Star &star, double radialFraction,
                    double population, const WorldConfig &config)
{
    const double age = std::clamp(star.age / std::max(config.massiveStarLifespan, 1.0), 0.0, 1.0);
    const double mass = std::clamp((star.mass - config.minStarMass)
        / std::max(config.maxStarMass - config.minStarMass, 1e-9), 0.0, 1.0);
    const double bulge = std::clamp(1.0 - radialFraction * 1.65, 0.0, 1.0);
    const double hot = mass * mass * (1.0 - 0.7 * age);
    const double tint = population + 0.50 * bulge + 0.36 * age
        + 0.18 * (1.0 - mass) - 0.93 * hot;
    const double warm = std::clamp(tint, 0.0, 1.0);
    const double cool = std::clamp(-tint, 0.0, 1.0);

    // Warm ivory through neutral white to pale blue, with no fluorescent hues.
    body.red = 1.0 - 0.29 * cool;
    body.green = 0.975 - 0.20 * warm - 0.12 * cool;
    body.blue = 0.95 - 0.43 * warm + 0.05 * cool;
}

std::array<double, 3> glowAccent(GalaxyMorphology morphology)
{
    switch (morphology) {
    case GalaxyMorphology::Spiral:       return {0.42, 0.61, 1.0};
    case GalaxyMorphology::BarredSpiral: return {0.77, 0.49, 1.0};
    case GalaxyMorphology::Elliptical:   return {1.0, 0.78, 0.53};
    case GalaxyMorphology::Lenticular:   return {1.0, 0.66, 0.46};
    case GalaxyMorphology::Irregular:    return {0.48, 0.70, 0.92};
    case GalaxyMorphology::Dwarf:        return {0.63, 0.64, 0.90};
    }
    return {1.0, 1.0, 1.0};
}

void appendGalaxy(RenderFrame &frame, const World &world, const Galaxy &galaxy,
                  const std::vector<HoleTarget> &targets, double opening)
{
    double cr = 1.0;
    double cg = 1.0;
    double cb = 1.0;
    galaxyColorRgb(galaxy.color, cr, cg, cb);

    const bool prototype = world.config().visualPrototype;
    const double strength = prototype ? inclinationStrength(world, galaxy) : 0.0;
    const double angle = double(galaxy.id % 97) * 2.399963;
    const Vec2 minorAxis{-std::sin(angle), std::cos(angle)};
    double inclination = 0.08 + 0.60 * double((galaxy.id * 37) % 79) / 78.0;
    if (galaxy.morphology == GalaxyMorphology::Elliptical) {
        inclination *= 0.35;
    } else if (galaxy.morphology == GalaxyMorphology::Lenticular) {
        inclination = std::max(inclination, 0.70);
    }
    const double flattening = inclination * strength;

    const bool centralBlackHole = galaxy.central.type == CentralMassType::BlackHole;
    // A dense core consumed at a horizon (#79) or fully disrupted by tides
    // (#81) keeps its public central record but no longer draws a light source.
    const bool centralPresent = galaxy.central.type != CentralMassType::Consumed
        && galaxy.central.mass > 0.0;
    if (centralPresent) {
        RenderObject body;
        body.id = galaxy.central.id;
        body.kind = centralBlackHole ? RenderKind::BlackHole : RenderKind::CentralMass;
        body.x = galaxy.central.position.x;
        body.y = galaxy.central.position.y;
        body.radius = centralBlackHole
            ? blackHoleHorizonRadius(galaxy.central.mass, world.config())
            : 1.5 + std::log10(std::max(galaxy.central.mass, 1.0)) * 0.6;
        if (!centralBlackHole) {
            applyTidalDeformation(body, world, targets, galaxy.central.position,
                                  galaxy.central.mass,
                                  tidalDenseCoreRadius(galaxy.central.mass));
        }
        body.brightness = 1.0;
        // The central mass reads a little hotter than its galaxy's stars.
        body.red = std::min(cr + 0.15, 1.0);
        body.green = std::min(cg + 0.15, 1.0);
        body.blue = std::min(cb + 0.15, 1.0);
        if (prototype) {
            body.textured = true;
            body.brightness = opening;
            if (!galaxy.stars.empty() && strength > 0.0) {
                const double abundance = std::min(1.0, double(galaxy.stars.size()) / 70.0);
                const bool rotates = galaxy.morphology == GalaxyMorphology::Spiral
                    || galaxy.morphology == GalaxyMorphology::BarredSpiral;
                const double spin = rotates ? frame.elapsedSeconds * 0.095 - angle : 0.0;
                body.galaxyLight = GalaxyLight{galaxy.morphology, galaxy.radius * 1.29,
                    opening * strength * abundance * 0.90, angle, 1.0 - flattening, spin};
            }
            body.red = 1.0;
            body.green = 0.89;
            body.blue = 0.72;
            if (centralBlackHole) {
                body.green = 0.80;
                body.blue = 0.59;
            }
        }
        frame.objects.push_back(body);
    }

    const double warmth = prototype ? populationWarmth(galaxy.color, galaxy.morphology) : 0.0;
    for (const Star &star : galaxy.stars) {
        RenderObject body;
        body.id = star.id;
        body.kind = RenderKind::Star;
        const Vec2 offset = star.position - galaxy.center;
        const double radialFraction = offset.length() / galaxy.radius;
        const double outerFade = std::clamp(2.0 - radialFraction, 0.0, 1.0);
        Vec2 projected = star.position
            - minorAxis * (offset.dot(minorAxis) * flattening * outerFade);
        // A galaxy's inclination projection must never pull a Star inside a
        // black hole's visible horizon before physics consumes it at the same
        // World radius. Keep the projected direction but hold at least the
        // physical radial distance from any horizon that the projection would
        // otherwise cover.
        for (const HoleTarget &target : targets) {
            const double horizon = blackHoleHorizonRadius(target.mass, world.config());
            if (!(horizon > 0.0)) {
                continue;
            }
            const Vec2 drawDelta = projected - target.position;
            const Vec2 physicalDelta = star.position - target.position;
            const double drawDistance = drawDelta.length();
            const double physicalDistance = physicalDelta.length();
            if (drawDistance < horizon && drawDistance < physicalDistance
                && physicalDistance > 1e-12) {
                const Vec2 direction = drawDistance > 1e-12
                    ? drawDelta / drawDistance
                    : physicalDelta / physicalDistance;
                projected = target.position + direction * physicalDistance;
            }
        }
        body.x = projected.x;
        body.y = projected.y;
        body.radius = 0.4 + std::sqrt(std::max(star.mass, 0.0)) * 0.18;
        applyTidalDeformation(body, world, targets, star.position, star.mass,
                              tidalStarRadius(star.mass));
        // Cooler, dimmer as a star ages relative to its lifespan.
        body.brightness = std::clamp(1.0 - star.age / 1800.0, 0.15, 1.0);
        body.red = cr;
        body.green = cg;
        body.blue = cb;
        if (prototype) {
            body.textured = true;
            const double variation = double((star.id * 31) % 67) / 66.0;
            body.radius *= 0.42 + variation * 0.42;
            const double outskirts = std::clamp((radialFraction - 0.55) / 0.52, 0.0, 1.0);
            const double edgeFade = outskirts * outskirts * (3.0 - 2.0 * outskirts);
            body.brightness *= opening * (0.20 + 0.80 * variation * variation)
                * (1.0 - 0.56 * strength * edgeFade);
            colorStarlight(body, star, radialFraction, warmth, world.config());
            const double youngBurst = star.bornInStarburst
                ? std::max(1.0 - star.age / 14.0, 0.0) : 0.0;
            body.brightness += youngBurst * (opening - body.brightness);
            body.radius *= 1.0 + 0.5 * youngBurst;
            if (youngBurst > 0.0) {
                body.red += (0.72 - body.red) * youngBurst;
                body.green += (0.92 - body.green) * youngBurst;
                body.blue += (1.0 - body.blue) * youngBurst;
            }
            if (star.diffuseHostRadius > 0.0) {
                body.diffuseRadius = std::clamp(star.diffuseHostRadius * (0.18 + 0.10 * variation), 10.0, 45.0);
                const auto accent = glowAccent(star.diffuseMorphology);
                const double tint = 0.40 + 0.43 * star.diffuseRadialFraction;
                RenderObject intrinsic;
                colorStarlight(intrinsic, star, star.diffuseRadialFraction,
                    populationWarmth(star.diffusePopulation, star.diffuseMorphology), world.config());
                body.diffuseColor = {
                    intrinsic.red * (1.0 - tint) + accent[0] * tint,
                    intrinsic.green * (1.0 - tint) + accent[1] * tint,
                    intrinsic.blue * (1.0 - tint) + accent[2] * tint,
                };
            } else if (star.bornInStarburst && star.age < 0.65) {
                // A small blue-white glow makes the young knot visible in the
                // native point batch, where individual Stars are pixel-sized.
                body.diffuseRadius = 15.0 * (1.0 - star.age / 0.65);
                body.diffuseColor = {0.20, 0.69, 1.0};
            }
        }
        frame.objects.push_back(body);
    }

    // Supernova dust clouds fade over their lifetime and never restore dust.
    for (const SupernovaRemnant &remnant : galaxy.remnants) {
        if (!remnant.alive()) {
            continue;
        }
        RenderObject cloud;
        cloud.id = remnant.id;
        cloud.kind = RenderKind::SupernovaRemnant;
        cloud.x = remnant.position.x;
        cloud.y = remnant.position.y;
        cloud.radius = remnant.radius * (1.0 + 0.6 * (remnant.age / std::max(remnant.lifetime, 1e-9)));
        cloud.brightness = std::clamp(remnant.brightness(), 0.0, 1.0);
        if (prototype) {
            // A compact, brief flash expands into the long-lived remnant.
            cloud.radius *= 0.28 + 0.72 * std::min(1.0, remnant.age / 1.2);
        }
        cloud.red = 1.0;
        cloud.green = 0.55;
        cloud.blue = 0.4;
        cloud.textured = prototype;
        frame.clouds.push_back(cloud);
    }
}

// Black holes are objects, not clouds: a compact dark body with a hot rim.
void appendBlackHoles(RenderFrame &frame, const World &world)
{
    for (const BlackHole &hole : world.blackHoles()) {
        RenderObject body;
        body.id = hole.id;
        body.kind = RenderKind::BlackHole;
        body.x = hole.position.x;
        body.y = hole.position.y;
        body.radius = blackHoleHorizonRadius(hole.mass, world.config());
        body.brightness = 1.0;
        // Violet rim so a hole reads as an absence of light, not a star.
        body.red = 0.55;
        body.green = 0.35;
        body.blue = 0.95;
        frame.objects.push_back(body);
    }
}

// Tidally stripped matter (#81): warm glowing fragments that follow the
// simulated debris stream and fade only at the end of their lifetime.
void appendDebris(RenderFrame &frame, const World &world,
                  const std::vector<HoleTarget> &targets)
{
    for (const Debris &piece : world.debris()) {
        RenderObject body;
        body.id = piece.id;
        body.kind = RenderKind::Debris;
        body.x = piece.position.x;
        body.y = piece.position.y;
        body.radius = piece.radius;
        applyTidalDeformation(body, world, targets, piece.position, piece.mass,
                              piece.radius);
        double fade = 1.0;
        if (piece.lifetime > 0.0) {
            const double remaining = 1.0 - piece.age / piece.lifetime;
            fade = std::clamp(remaining, 0.0, 1.0);
            fade = fade * fade * (3.0 - 2.0 * fade);
        }
        body.brightness = std::clamp(0.25 + 0.75 * fade, 0.0, 1.0);
        body.red = 1.0;
        body.green = 0.68;
        body.blue = 0.36;
        body.textured = world.config().visualPrototype;
        frame.objects.push_back(body);
    }
}

double nebulaRotationForSeed(std::uint64_t seed)
{
    std::uint64_t x = seed + 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return double(x >> 11) * (1.0 / 9007199254740992.0) * 6.28318530717958647692;
}

// Per-Nebula opening: the first Nebula begins at the opening Tick, the others
// begin at their distinct seeded delays within ~0.35 s, and every Nebula
// reaches its developed footprint by kNebulaEntranceDurationSeconds. Each
// entrance is a continuous eased fade from zero opacity with a modest eased
// expansion; after opening the footprint is steady. Consumption only dims the
// cloud very lightly and never changes its size. Positions stay fixed at the
// seeded World location throughout.
void appendNebulae(RenderFrame &frame, const World &world)
{
    const double cycleElapsed = world.cycle().elapsedInCycle();
    const bool dustBearing = world.initialDust() > 0.0;
    for (const Nebula &nebula : world.nebulae()) {
        RenderObject cloud;
        cloud.id = nebula.id;
        cloud.kind = RenderKind::Nebula;
        cloud.x = nebula.position.x;
        cloud.y = nebula.position.y;
        cloud.nebulaType = static_cast<int>(nebula.appearanceType);
        cloud.nebulaSeed = nebula.appearanceSeed;
        cloud.nebulaRotation = nebulaRotationForSeed(nebula.appearanceSeed);
        const double fraction = std::clamp(nebula.brightness(), 0.0, 1.0);

        // The pre-delay footprint matches the beginning of the entrance so no
        // size step can occur at the seeded stagger.
        double entranceOpacity = 1.0;
        double entranceScale = 1.0;
        if (dustBearing) {
            if (cycleElapsed < nebula.entranceDelay) {
                entranceOpacity = 0.0;
                entranceScale = 0.92;
            } else {
                const double span = std::max(
                    kNebulaEntranceDurationSeconds - nebula.entranceDelay, 1e-6);
                const double t = std::clamp((cycleElapsed - nebula.entranceDelay) / span,
                                            0.0, 1.0);
                const double eased = t * t * (3.0 - 2.0 * t);
                entranceOpacity = eased;
                entranceScale = 0.92 + 0.08 * eased;
            }
        }

        // Very light dimming with consumption: 8% at most, eased flat at both
        // ends so a single formation event barely moves the rendered opacity.
        const double depletionDim = 0.92 + 0.08 * (fraction * fraction * (3.0 - 2.0 * fraction));
        cloud.radius = nebula.radius * entranceScale;
        if (world.config().visualPrototype) {
            cloud.textured = true;
            cloud.radius *= 2.4;
        }
        cloud.brightness = std::clamp(depletionDim * entranceOpacity, 0.0, 1.0);
        cloud.red = 0.55;
        cloud.green = 0.45;
        cloud.blue = 0.85;
        frame.clouds.push_back(cloud);
    }
}

void appendDustBudget(RenderFrame &frame, const World &world)
{
    frame.dustRemaining = world.dustRemaining();
    frame.initialDust = world.initialDust();
    frame.dustFraction = world.initialDust() > 0.0
        ? std::clamp(frame.dustRemaining / frame.initialDust, 0.0, 1.0)
        : 0.0;
}

} // namespace

RenderFrame buildViewModel(const World &world)
{
    RenderFrame frame;
    frame.tick = world.tick();
    frame.elapsedSeconds = world.elapsedSeconds();
    frame.worldBounds = world.sizing().bounds;
    const double age = std::clamp(world.cycle().elapsedInCycle() / 2.8, 0.0, 1.0);
    const double opening = !world.config().visualPrototype || world.initialDust() <= 0.0
        ? 1.0
        : age * age * (3.0 - 2.0 * age);
    std::size_t objectCount = world.blackHoles().size() + world.debrisCount();
    for (const Galaxy &galaxy : world.galaxies()) {
        const bool centralPresent = galaxy.central.type != CentralMassType::Consumed
            && galaxy.central.mass > 0.0;
        objectCount += (centralPresent ? 1 : 0) + galaxy.stars.size();
    }
    frame.objects.reserve(objectCount);
    const std::vector<HoleTarget> targets = blackHoleTargets(world);
    for (const Galaxy &galaxy : world.galaxies()) {
        appendGalaxy(frame, world, galaxy, targets, opening);
    }
    appendBlackHoles(frame, world);
    appendDebris(frame, world, targets);
    appendNebulae(frame, world);
    appendDustBudget(frame, world);
    return frame;
}

} // namespace galactic
