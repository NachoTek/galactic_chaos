#include "core/viewmodel.h"
#include "core/stellar.h"
#include "core/starprojection.h"

#include <algorithm>
#include <cmath>

namespace galactic {

namespace {

// #82: project the local tidal field onto the drawn body. The physical
// ratio uses the same body size and self-binding as tidal stripping (#81);
// the long axis points from the drawn position toward the attracting hole,
// and both stretch and narrowing increase monotonically with the ratio.
void applyTidalDeformation(RenderObject &body, const World &world,
                           const std::vector<ProjectionHorizon> &targets,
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
    const ProjectionHorizon *best = nullptr;
    double bestRatio = start;
    for (const ProjectionHorizon &target : targets) {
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

// Compress the stellar temperature range into warm red through neutral
// sunlight to blue-white. Keep the palette legible against the dark sky.
void colorStarlight(RenderObject &body, double temperature)
{
    const double warm = std::clamp((5772.0 - temperature) / 5000.0, 0.0, 1.0);
    const double cool = std::clamp((temperature - 5772.0) / 22000.0, 0.0, 1.0);
    body.red = 1.0 - 0.37 * cool;
    body.green = 0.96 - 0.58 * warm - 0.18 * cool;
    body.blue = 0.92 - 0.78 * warm + 0.08 * cool;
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
                  const std::vector<ProjectionHorizon> &targets, double opening)
{
    double cr = 1.0;
    double cg = 1.0;
    double cb = 1.0;
    galaxyColorRgb(galaxy.color, cr, cg, cb);

    const bool prototype = world.config().visualPrototype;
    const StarProjection projection(world, galaxy);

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
            if (!galaxy.stars.empty() && projection.strength > 0.0) {
                const double abundance = std::min(1.0, double(galaxy.stars.size()) / 70.0);
                const bool rotates = galaxy.morphology == GalaxyMorphology::Spiral
                    || galaxy.morphology == GalaxyMorphology::BarredSpiral;
                const double spin = rotates ? frame.elapsedSeconds * 0.095 - projection.angle : 0.0;
                body.galaxyLight = GalaxyLight{galaxy.morphology, galaxy.radius * 1.29,
                    opening * projection.strength * abundance * 0.90, projection.angle,
                    1.0 - projection.flattening, spin};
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

    for (const Star &star : galaxy.stars) {
        RenderObject body;
        body.id = star.id;
        body.kind = RenderKind::Star;
        const Vec2 projected = projection.position(star.position, targets);
        body.x = projected.x;
        body.y = projected.y;
        const StellarProperties stellar = stellarProperties(star);
        body.radius = std::min(0.45 * std::sqrt(stellar.radius), 2.6);
        if (stellar.stellarClass == StellarClass::WhiteDwarf
            || stellar.stellarClass == StellarClass::NeutronStar) {
            // Keep the unresolved remnant visible in both Star render paths.
            body.radius = std::max(body.radius, 0.35);
        }
        applyTidalDeformation(body, world, targets, star.position, star.mass,
                              tidalStarRadius(star.mass));
        const double light = 0.68 * std::sqrt(std::sqrt(stellar.luminosity));
        body.brightness = opening * light / (1.0 + light);
        colorStarlight(body, stellar.temperature);
        body.textured = true;
        if (prototype) {
            const double variation = double((star.id * 31) % 67) / 66.0;
            if (star.diffuseHostRadius > 0.0) {
                body.diffuseRadius = std::clamp(star.diffuseHostRadius * (0.18 + 0.10 * variation), 10.0, 45.0);
                const auto accent = glowAccent(star.diffuseMorphology);
                const double tint = 0.40 + 0.43 * star.diffuseRadialFraction;
                body.diffuseColor = {
                    body.red * (1.0 - tint) + accent[0] * tint,
                    body.green * (1.0 - tint) + accent[1] * tint,
                    body.blue * (1.0 - tint) + accent[2] * tint,
                };
            } else if (star.bornInStarburst && star.age < 0.65) {
                // A small blue-white glow makes the young knot visible in the
                // native point batch, where individual Stars are pixel-sized.
                body.diffuseRadius = 15.0 * (1.0 - star.age / 0.65);
                body.diffuseColor = {body.red, body.green, body.blue};
            }
        }
        frame.objects.push_back(body);
    }

    // Ejecta fade over their lifetime and never restore dust.
    for (const SupernovaRemnant &remnant : galaxy.remnants) {
        if (!remnant.alive()) {
            continue;
        }
        RenderObject cloud;
        cloud.id = remnant.id;
        cloud.kind = RenderKind::SupernovaRemnant;
        const Vec2 projected = projection.position(remnant.position, targets);
        cloud.x = projected.x;
        cloud.y = projected.y;
        // The ejecta start compact and decelerate as they expand past the
        // short-lived front. The progenitor sets both scales.
        const double ageSquared = remnant.age * remnant.age;
        cloud.radius = 0.12 * remnant.blastRadius
            + 2.45 * remnant.radius * (ageSquared / (ageSquared + 0.81));
        const double fade = std::clamp(remnant.brightness(), 0.0, 1.0);
        // Ease the settled dust out with zero slope at both ends of its life
        // while keeping the existing ignition entrance and flash timing.
        const double easedFade = fade * fade * (3.0 - 2.0 * fade);
        cloud.brightness = easedFade * std::clamp((remnant.age - 0.12) / 0.52, 0.0, 1.0);
        SupernovaLight light;
        light.seed = world.seed() ^ (remnant.id * 0x9e3779b97f4a7c15ULL);
        const double flash = std::clamp(1.0 - (remnant.age - 0.20) / 0.52, 0.0, 1.0);
        light.flash = flash * flash;
        for (std::size_t i = 0; i < light.litSectors.size(); ++i) {
            const double ignition = remnant.ignition[i];
            if (ignition > 0.0)
                light.litSectors[i] = std::exp(-(remnant.age + 1.0 - ignition) / 1.6);
        }
        cloud.supernovaLight = std::make_shared<SupernovaLight>(light);
        cloud.red = 1.0;
        cloud.green = 0.55;
        cloud.blue = 0.4;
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
                  const std::vector<ProjectionHorizon> &targets)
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

// Visual shock-ring opacity over simulated seconds since collapse. The early
// expansion keeps the stock falloff; fading starts at 0.48 s and eases to
// exact zero at the end of the presentation lifetime, including the tail
// after the physical sweep has finished.
double shockRingBrightness(double elapsedSeconds)
{
    constexpr double fadeStartSeconds = 0.48;
    const double travel = std::clamp(elapsedSeconds / kShockExpansionSeconds, 0.0, 1.0);
    const double base = 0.85 - 0.53 * travel;
    const double fadeProgress = std::clamp(
        (elapsedSeconds - fadeStartSeconds) / (kShockVisualSeconds - fadeStartSeconds),
        0.0, 1.0);
    const double fade = 1.0 - fadeProgress * fadeProgress * (3.0 - 2.0 * fadeProgress);
    return base * fade;
}

void appendShockRing(RenderFrame &frame, std::uint64_t id, double x, double y,
                     double radius, double brightness)
{
    RenderObject ring;
    ring.id = id;
    ring.kind = RenderKind::ShockFront;
    ring.x = x;
    ring.y = y;
    ring.radius = radius;
    ring.brightness = brightness;
    ring.red = 1.0;
    ring.green = 0.81;
    ring.blue = 0.62;
    frame.clouds.push_back(ring);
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
    const std::vector<ProjectionHorizon> targets = projectionHorizons(world);
    for (const Galaxy &galaxy : world.galaxies()) {
        appendGalaxy(frame, world, galaxy, targets, opening);
    }
    appendBlackHoles(frame, world);
    appendDebris(frame, world, targets);
    appendNebulae(frame, world);
    for (const ShockFront &front : world.shockFronts()) {
        appendShockRing(frame, front.id, front.position.x, front.position.y,
                        front.radius, shockRingBrightness(front.age));
    }
    for (const ShockGlow &glow : world.shockGlows()) {
        appendShockRing(frame, glow.id, glow.position.x, glow.position.y,
                        glow.radius, shockRingBrightness(glow.age));
    }
    appendDustBudget(frame, world);
    return frame;
}

} // namespace galactic
