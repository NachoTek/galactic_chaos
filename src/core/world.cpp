#include "core/world.h"

#include "core/galaxy_catalog.h"
#include "core/rng.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace galactic {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

// FNV-1a 64-bit helpers for the deterministic digest.
std::uint64_t fnvMix(std::uint64_t hash, const void *data, std::size_t len)
{
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (std::size_t i = 0; i < len; ++i) {
        hash ^= static_cast<std::uint64_t>(bytes[i]);
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

std::uint64_t fnvMixU64(std::uint64_t hash, std::uint64_t value)
{
    return fnvMix(hash, &value, sizeof(value));
}

std::uint64_t fnvMixDouble(std::uint64_t hash, double value)
{
    // Normalize negative zero so logically identical states hash identically.
    if (value == 0.0) {
        value = 0.0;
    }
    return fnvMix(hash, &value, sizeof(value));
}

std::uint64_t fnvMixString(std::uint64_t hash, const std::string &value)
{
    hash = fnvMixU64(hash, value.size());
    return fnvMix(hash, value.data(), value.size());
}

double stellarMass(const Galaxy &galaxy)
{
    double mass = 0.0;
    for (const Star &star : galaxy.stars)
        mass += star.mass;
    return mass;
}

void sampleDiffuseStarlight(Star &star, const Galaxy &galaxy, std::size_t population)
{
    const auto stride = std::max<std::size_t>(1, population / 55);
    if (star.id % stride != 0)
        return;
    star.diffuseHostRadius = galaxy.radius;
    star.diffuseRadialFraction = std::min(1.0, (star.position - galaxy.center).length() / galaxy.radius);
    star.diffuseMorphology = galaxy.morphology;
    star.diffusePopulation = galaxy.color;
}

Vec2 unitFromAngle(double angle)
{
    return {std::cos(angle), std::sin(angle)};
}

// --- Procedural filler distributions (#5) ---------------------------------

GalaxyMorphology sampleFillerMorphology(Rng &rng)
{
    // Plausible mix for a volume-limited field sample: disk galaxies dominate,
    // ellipticals/lenticulars are common, irregulars/dwarfs fill the rest.
    const double u = rng.nextDouble();
    if (u < 0.34) {
        return GalaxyMorphology::Spiral;
    }
    if (u < 0.54) {
        return GalaxyMorphology::BarredSpiral;
    }
    if (u < 0.70) {
        return GalaxyMorphology::Elliptical;
    }
    if (u < 0.80) {
        return GalaxyMorphology::Lenticular;
    }
    if (u < 0.92) {
        return GalaxyMorphology::Irregular;
    }
    return GalaxyMorphology::Dwarf;
}

GalaxyColor fillerColorFor(GalaxyMorphology morphology, Rng &rng)
{
    const double u = rng.nextDouble();
    switch (morphology) {
    case GalaxyMorphology::Spiral:
    case GalaxyMorphology::BarredSpiral:
        return u < 0.55 ? GalaxyColor::BlueWhite : GalaxyColor::White;
    case GalaxyMorphology::Irregular:
    case GalaxyMorphology::Dwarf:
        return u < 0.75 ? GalaxyColor::BlueWhite : GalaxyColor::White;
    case GalaxyMorphology::Elliptical:
    case GalaxyMorphology::Lenticular:
        return u < 0.5 ? GalaxyColor::YellowWhite : GalaxyColor::OrangeRed;
    }
    return GalaxyColor::White;
}

double morphologySizeFactor(GalaxyMorphology morphology)
{
    switch (morphology) {
    case GalaxyMorphology::Spiral:
        return 1.0;
    case GalaxyMorphology::BarredSpiral:
        return 1.05;
    case GalaxyMorphology::Elliptical:
        return 1.15;
    case GalaxyMorphology::Lenticular:
        return 1.0;
    case GalaxyMorphology::Irregular:
        return 0.8;
    case GalaxyMorphology::Dwarf:
        return 0.55;
    }
    return 1.0;
}

CentralMassType sampleFillerCentralType(Rng &rng)
{
    const double u = rng.nextDouble();
    if (u < 0.70) {
        return CentralMassType::DenseCore;
    }
    if (u < 0.85) {
        return CentralMassType::BlackHole;
    }
    return CentralMassType::NeutronRemnant;
}

// Radius fraction for a star inside a swarm. Different morphologies produce
// recognisably different profiles: old ellipticals are centrally concentrated,
// disks show a visible ring, irregulars fill their volume.
double sampleRadiusFraction(GalaxyMorphology morphology, double u)
{
    switch (morphology) {
    case GalaxyMorphology::Elliptical:
        return std::pow(u, 0.85);
    case GalaxyMorphology::Lenticular:
        return std::pow(u, 0.7);
    case GalaxyMorphology::Spiral:
    case GalaxyMorphology::BarredSpiral:
        return 0.18 + 0.82 * std::sqrt(u);
    case GalaxyMorphology::Irregular:
    case GalaxyMorphology::Dwarf:
        return std::sqrt(u);
    }
    return std::sqrt(u);
}

// Bias the angle toward two logarithmic arms for disk morphologies.
double sampleSwarmAngle(GalaxyMorphology morphology, double radiusFraction, double uAngle, double uJitter)
{
    if (morphology != GalaxyMorphology::Spiral && morphology != GalaxyMorphology::BarredSpiral) {
        return uAngle * kTwoPi;
    }
    const double armCount = 2.0;
    const double armWidth = kTwoPi / armCount;
    const double twist = 3.4 * radiusFraction;
    const double armPhase = std::fmod(uAngle * kTwoPi + twist, kTwoPi);
    const double armBase = std::floor(armPhase / armWidth) * armWidth;
    const double armCenter = armBase + armWidth * 0.5;
    const double spread = armWidth * 0.55;
    return armCenter + (uJitter - 0.5) * spread + twist * 0.15;
}

// Modulate the density continuously so the arms and bar retain inter-arm Stars.
double surveyAngle(GalaxyMorphology morphology, double radius, double azimuth, double scatter)
{
    if (morphology == GalaxyMorphology::Irregular || morphology == GalaxyMorphology::Dwarf) {
        return azimuth - 0.24 * std::sin(3.0 * azimuth + 2.7 * radius)
            + 0.13 * (scatter - 0.5);
    }
    if (morphology != GalaxyMorphology::Spiral && morphology != GalaxyMorphology::BarredSpiral)
        return azimuth;

    const bool barred = morphology == GalaxyMorphology::BarredSpiral;
    const double windingRadius = barred ? std::max(0.0, radius - 0.34) : radius;
    const double phase = 3.9 * std::log1p(windingRadius * 1.5);
    const double contrast = barred && radius < 0.34 ? 0.91 : 0.83;
    return azimuth - 0.5 * contrast * std::sin(2.0 * (azimuth - phase))
        + 0.18 * (scatter - 0.5);
}

double computeStarLifespan(double mass, const WorldConfig &config)
{
    if (mass < config.massiveStarMassThreshold || mass <= 0.0) {
        return 0.0;
    }
    // More massive stars burn out sooner. Tasked at the threshold lifespan.
    const double life = config.massiveStarLifespan * (config.massiveStarMassThreshold / mass);
    return std::max(life, 1e-3);
}

// Allocate an integer star budget across galaxies by weight, honouring a
// minimum per galaxy and preserving the exact total.
std::vector<std::uint64_t> allocateStars(const std::vector<double> &weights, std::uint64_t budget, std::uint64_t minPer)
{
    const std::size_t n = weights.size();
    std::vector<std::uint64_t> counts(n, 0);
    if (n == 0) {
        return counts;
    }

    if (minPer * n >= budget) {
        std::uint64_t left = budget;
        for (std::size_t i = 0; i < n && left > 0; ++i) {
            counts[i] = 1;
            --left;
        }
        return counts;
    }

    for (std::size_t i = 0; i < n; ++i) {
        counts[i] = minPer;
    }
    std::uint64_t remaining = budget - minPer * n;

    double totalWeight = 0.0;
    for (double w : weights) {
        totalWeight += std::max(w, 1e-9);
    }

    std::vector<double> fractions(n, 0.0);
    std::uint64_t assigned = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double exact = static_cast<double>(remaining) * (std::max(weights[i], 1e-9) / totalWeight);
        const auto whole = static_cast<std::uint64_t>(std::floor(exact));
        counts[i] += whole;
        assigned += whole;
        fractions[i] = exact - static_cast<double>(whole);
    }

    std::uint64_t leftover = remaining - assigned;
    while (leftover > 0) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < n; ++i) {
            if (fractions[i] > fractions[best]) {
                best = i;
            }
        }
        ++counts[best];
        fractions[best] = -1.0;
        --leftover;
    }
    return counts;
}

} // namespace

const char *centralMassTypeName(CentralMassType type)
{
    switch (type) {
    case CentralMassType::DenseCore:
        return "dense-core";
    case CentralMassType::BlackHole:
        return "black-hole";
    case CentralMassType::NeutronRemnant:
        return "neutron-remnant";
    }
    return "unknown";
}

const char *galaxyMorphologyName(GalaxyMorphology morphology)
{
    switch (morphology) {
    case GalaxyMorphology::Spiral:
        return "spiral";
    case GalaxyMorphology::BarredSpiral:
        return "barred-spiral";
    case GalaxyMorphology::Elliptical:
        return "elliptical";
    case GalaxyMorphology::Irregular:
        return "irregular";
    case GalaxyMorphology::Lenticular:
        return "lenticular";
    case GalaxyMorphology::Dwarf:
        return "dwarf";
    }
    return "unknown";
}

const char *galaxyColorName(GalaxyColor color)
{
    switch (color) {
    case GalaxyColor::BlueWhite:
        return "blue-white";
    case GalaxyColor::White:
        return "white";
    case GalaxyColor::YellowWhite:
        return "yellow-white";
    case GalaxyColor::OrangeRed:
        return "orange-red";
    }
    return "unknown";
}

void galaxyColorRgb(GalaxyColor color, double &r, double &g, double &b)
{
    switch (color) {
    case GalaxyColor::BlueWhite:
        r = 0.72;
        g = 0.82;
        b = 1.0;
        break;
    case GalaxyColor::White:
        r = 0.95;
        g = 0.95;
        b = 0.97;
        break;
    case GalaxyColor::YellowWhite:
        r = 1.0;
        g = 0.93;
        b = 0.74;
        break;
    case GalaxyColor::OrangeRed:
        r = 1.0;
        g = 0.72;
        b = 0.55;
        break;
    }
}

double blackHoleCaptureRadius(const BlackHole &blackHole, const WorldConfig &config)
{
    const double scaled = config.blackHoleCaptureScale * std::cbrt(std::max(blackHole.mass, 0.0));
    return std::max(scaled, config.blackHoleCaptureRadiusMin);
}

World World::generate(const Topology &topology, std::uint64_t seed, const WorldConfig &config)
{
    World world;
    world.seed_ = seed;
    world.topology_ = topology;
    world.config_ = config;
    world.cycle_ = Cycle(config.cycle);
    world.sizing_ = computeWorldSizing(topology, config.density);
    world.rng_ = Rng(seed);

    if (!topology.isValid() || world.sizing_.expectedStars == 0) {
        return world;
    }

    Rng &rng = world.rng_;
    const WorldBounds bounds = world.sizing_.bounds;
    const std::uint64_t galaxyCount = world.sizing_.expectedGalaxies;
    const std::uint64_t starBudget = world.sizing_.expectedStars;
    const double nominalRadius = std::max(world.sizing_.galaxyRadius, 1.0);

    // Place galaxy centers on a seeded jittered grid over the World bounds,
    // inset by one nominal galaxy radius so swarms stay inside the World.
    const auto cols = static_cast<std::uint64_t>(std::ceil(std::sqrt(static_cast<double>(galaxyCount))));
    const std::uint64_t rows = (galaxyCount + cols - 1) / cols;
    const double insetX = std::min(nominalRadius, bounds.width() * 0.25);
    const double insetY = std::min(nominalRadius, bounds.height() * 0.25);
    const double usableW = std::max(bounds.width() - 2.0 * insetX, 1.0);
    const double usableH = std::max(bounds.height() - 2.0 * insetY, 1.0);
    const double cellW = usableW / static_cast<double>(cols);
    const double cellH = usableH / static_cast<double>(rows);

    const std::vector<GalaxyArchetype> &anchors = config.visualPrototype && galaxyCount >= 5
        ? galaxySurveyAnchors() : galaxyAnchors();
    const std::uint64_t anchorCount =
        config.includeAnchors ? std::min<std::uint64_t>(anchors.size(), galaxyCount) : 0;

    world.galaxies_.reserve(static_cast<std::size_t>(galaxyCount));
    std::vector<double> weights;
    weights.reserve(static_cast<std::size_t>(galaxyCount));

    // --- Phase 1: galaxy identity, center, size, central mass --------------
    for (std::uint64_t g = 0; g < galaxyCount; ++g) {
        Galaxy galaxy;
        galaxy.id = world.nextObjectId_++;

        const std::uint64_t col = g % cols;
        const std::uint64_t row = g / cols;
        const double jitterX = rng.range(0.15, 0.85);
        const double jitterY = rng.range(0.15, 0.85);
        galaxy.center = {bounds.minX + insetX + (static_cast<double>(col) + jitterX) * cellW,
                         bounds.minY + insetY + (static_cast<double>(row) + jitterY) * cellH};

        double sizeFactor = 1.0;
        double centralFactor = 1.0;

        if (g < anchorCount) {
            const GalaxyArchetype &archetype = anchors[static_cast<std::size_t>(g)];
            galaxy.name = archetype.name;
            galaxy.morphology = archetype.morphology;
            galaxy.color = archetype.color;
            galaxy.anchor = true;
            sizeFactor = archetype.sizeFactor;
            centralFactor = archetype.centralMassFactor;
            galaxy.central.type = archetype.centralType;
        } else {
            galaxy.morphology = sampleFillerMorphology(rng);
            galaxy.color = fillerColorFor(galaxy.morphology, rng);
            galaxy.anchor = false;
            galaxy.name = "Filler-" + std::to_string(g);
            sizeFactor = morphologySizeFactor(galaxy.morphology);
            centralFactor = 1.0;
            galaxy.central.type = sampleFillerCentralType(rng);
        }

        galaxy.radius = nominalRadius * sizeFactor * rng.range(0.9, 1.1);

        galaxy.central.id = world.nextObjectId_++;
        galaxy.central.mass = rng.range(config.minCentralMass, config.maxCentralMass) * centralFactor;
        galaxy.central.position = galaxy.center;

        // Seeded bulk motion, so galaxies drift and can meet inside the World
        // (#10). Small by default; stars' own orbital speeds are of the same
        // order, so slow drift never strips a swarm.
        if (config.enableGalaxyDynamics && config.galaxyInitialSpeedMax > 0.0) {
            galaxy.velocity =
                unitFromAngle(rng.range(0.0, kTwoPi)) * rng.range(0.0, config.galaxyInitialSpeedMax);
        }

        weights.push_back(galaxy.radius * galaxy.radius);
        world.galaxies_.push_back(std::move(galaxy));
    }

    // --- Phase 2: split the finite star budget by swarm area ---------------
    const std::vector<std::uint64_t> starCounts =
        allocateStars(weights, starBudget, config.density.minStarsPerGalaxy);

    for (std::size_t gi = 0; gi < world.galaxies_.size(); ++gi) {
        Galaxy &galaxy = world.galaxies_[gi];
        const std::uint64_t starCount = starCounts[gi];
        galaxy.stars.reserve(static_cast<std::size_t>(starCount));

        const double escape = std::sqrt(2.0 * kGravitationalConstant * galaxy.central.mass / galaxy.radius);

        for (std::uint64_t s = 0; s < starCount; ++s) {
            Star star;
            star.id = world.nextObjectId_++;

            // Shape-specific radial profile, always inside the swarm.
            const double radialSample = rng.nextDouble();
            double radiusFraction = sampleRadiusFraction(galaxy.morphology, radialSample);
            double angle;
            if (config.visualPrototype) {
                // Disks are populated all the way to the centre.
                if (galaxy.morphology == GalaxyMorphology::Spiral
                    || galaxy.morphology == GalaxyMorphology::BarredSpiral) {
                    radiusFraction = std::sqrt(radialSample);
                }
                const double azimuth = kTwoPi * (double(s) + rng.nextDouble()) / double(starCount);
                angle = surveyAngle(galaxy.morphology, radiusFraction, azimuth, rng.nextDouble());
                if (galaxy.morphology == GalaxyMorphology::Irregular)
                    radiusFraction *= 0.83 + 0.17 * std::sin(2.0 * angle + 1.2);
            } else {
                angle = sampleSwarmAngle(galaxy.morphology, radiusFraction, rng.nextDouble(), rng.nextDouble());
            }
            const double r = std::max(galaxy.radius * radiusFraction, 0.01 * galaxy.radius);
            const Vec2 radial = unitFromAngle(angle);
            star.position = galaxy.center + radial * r;

            // Orbit-consistent tangential velocity for a circular orbit,
            // slightly sub-circular so every star is bound (speed < escape).
            const double circular = std::sqrt(kGravitationalConstant * galaxy.central.mass / r);
            const double speedFactor = rng.range(0.85, 1.0);
            const double radialFactor = rng.range(-0.05, 0.05);
            const Vec2 tangential = radial.perpendicular();
            star.velocity = tangential * (circular * speedFactor) + radial * (circular * radialFactor);

            // Guard the binding invariant against floating-point edge cases.
            const double speed = star.velocity.length();
            if (speed >= escape) {
                star.velocity = star.velocity * (0.9 * escape / speed);
            }

            star.mass = rng.range(config.minStarMass, config.maxStarMass);
            star.age = rng.range(0.0, config.massiveStarLifespan * 0.5);
            star.lifeExpectancy = computeStarLifespan(star.mass, config);

            galaxy.stars.push_back(star);
        }
    }

    if (config.visualPrototype) {
        for (Galaxy &galaxy : world.galaxies_) {
            const double stars = stellarMass(galaxy);
            const double scale = std::max(1.0, galaxy.radius * 0.42);
            for (Star &star : galaxy.stars) {
                sampleDiffuseStarlight(star, galaxy, galaxy.stars.size());
                const double radius = (star.position - galaxy.center).length();
                const double enclosed = stars * std::pow(radius / std::hypot(radius, scale), 3);
                star.velocity *= std::sqrt(1.0 + enclosed / galaxy.central.mass);
                star.velocity += galaxy.velocity;
            }
        }
    }

    // --- Phase 3: seed the finite dust budget and nebulae (#6) -------------
    world.placeNebulae();

    return world;
}

void World::placeNebulae()
{
    const WorldBounds bounds = sizing_.bounds;
    // The dust budget follows the covered display area, like the population
    // (#23): gaps in the arrangement never inflate the reservoir.
    const double area = sizing_.coveredArea;
    if (area <= 0.0 || config_.dust.dustPerLogicalPixelSquared <= 0.0) {
        initialDust_ = 0.0;
        return;
    }

    const double rawDust = area * config_.dust.dustPerLogicalPixelSquared;
    const double dustTotal = std::max(std::round(rawDust), 1.0);
    initialDust_ = dustTotal;

    std::uint64_t count = static_cast<std::uint64_t>(std::llround(area * config_.dust.nebulaePerLogicalPixelSquared));
    count = std::max(count, config_.dust.minNebulae);
    count = std::min(count, config_.dust.maxNebulae);
    if (count == 0) {
        return;
    }

    const double shorterSide = std::max(std::min(bounds.width(), bounds.height()), 1.0);
    const double baseRadius = config_.dust.nebulaRadiusFactor * shorterSide;

    const double baseDust = dustTotal / static_cast<double>(count);
    double assigned = 0.0;

    nebulae_.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        Nebula nebula;
        nebula.id = nextObjectId_++;

        // Anchor nebulae near a galaxy so their star formation feeds a swarm.
        if (config_.dust.nebulaFocus) {
            const double offset = (static_cast<double>(i) + 0.5) / static_cast<double>(count) - 0.5;
            nebula.position = *config_.dust.nebulaFocus + Vec2{0.0, offset * baseRadius};
        } else if (!galaxies_.empty()) {
            const std::size_t host = static_cast<std::size_t>(rng_.nextBounded(galaxies_.size()));
            const Galaxy &galaxy = galaxies_[host];
            const double angle = rng_.range(0.0, kTwoPi);
            const double offset = rng_.range(0.0, galaxy.radius * 0.6);
            nebula.position = galaxy.center + unitFromAngle(angle) * offset;
        } else {
            nebula.position = {rng_.range(bounds.minX, bounds.maxX), rng_.range(bounds.minY, bounds.maxY)};
        }
        nebula.position.x = std::clamp(nebula.position.x, bounds.minX, bounds.maxX);
        nebula.position.y = std::clamp(nebula.position.y, bounds.minY, bounds.maxY);

        nebula.radius = baseRadius * rng_.range(0.7, 1.3);
        if (i + 1 == count) {
            nebula.dust = std::max(dustTotal - assigned, 0.0);
        } else {
            nebula.dust = baseDust;
            assigned += baseDust;
        }
        nebula.initialDust = nebula.dust;
        nebulae_.push_back(nebula);
    }
}

void World::tryFormStar()
{
    if (config_.dust.starFormationDustCost <= 0.0 || nebulae_.empty()) {
        return;
    }

    // Any nebula that still holds dust is a candidate: a reservoir below one
    // star's cost forms a final lighter star instead of stranding its dust.
    // That is the root fix for the old ~6 % floor (#26).
    std::vector<std::size_t> candidates;
    candidates.reserve(nebulae_.size());
    for (std::size_t i = 0; i < nebulae_.size(); ++i) {
        if (nebulae_[i].dust > 1e-9) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) {
        return;
    }

    const std::size_t chosen = candidates[static_cast<std::size_t>(rng_.nextBounded(candidates.size()))];
    Nebula &nebula = nebulae_[chosen];

    // A massive nebula that has spent a good share of its dust condenses into
    // a new dwarf galaxy (#27). This consumes dust, so it composes with the
    // finite-budget endgame rather than competing with it. If every galaxy has
    // been consumed, a dust-bearing nebula is forced to condense so the
    // remaining budget can still be spent and depletion stays reachable.
    const bool noGalaxies = galaxies_.empty();
    const bool massiveEnough = nebula.initialDust >= config_.dust.galaxyFormationMinInitialDust || noGalaxies;
    const bool readyToCondense = noGalaxies
        || (!nebula.galaxySeeded
            && nebula.dust <= config_.dust.galaxyFormationDustFraction * nebula.initialDust);
    if (massiveEnough && readyToCondense && nebula.dust > 1e-9) {
        if (noGalaxies) {
            nebula.galaxySeeded = false; // re-condense a host for the dust
        }
        if (spawnGalaxyFromNebula(chosen)) {
            return;
        }
    }

    formStar(nebula, false);
}

void World::triggerStarbursts(Encounter &encounter, const Vec2 &midpoint)
{
    constexpr double durationSeconds = 6.0;
    constexpr double minimumStarCosts = 8.0;
    const double cost = config_.dust.starFormationDustCost;
    if (config_.dust.starburstIntervalSeconds <= 0.0 || cost <= 0.0) {
        return;
    }

    for (Nebula &nebula : nebulae_) {
        if (nebula.starburstEndsAt > elapsed_ || nebula.dust < minimumStarCosts * cost
            || (nebula.position - midpoint).lengthSquared() > nebula.radius * nebula.radius
            || std::find(encounter.triggeredNebulae.begin(), encounter.triggeredNebulae.end(), nebula.id)
                != encounter.triggeredNebulae.end()) {
            continue;
        }
        encounter.triggeredNebulae.push_back(nebula.id);
        nebula.starburstEndsAt = elapsed_ + durationSeconds;
        nebula.nextStarburstBirthAt = elapsed_;
    }
}

void World::stepStarbursts()
{
    const double interval = std::max(config_.dust.starburstIntervalSeconds, kFixedTimestepSeconds);
    for (Nebula &nebula : nebulae_) {
        if (nebula.starburstEndsAt == 0.0) {
            continue;
        }
        while (nebula.nextStarburstBirthAt < nebula.starburstEndsAt
               && nebula.nextStarburstBirthAt <= elapsed_ && nebula.dust > 1e-9 && !galaxies_.empty()) {
            formStar(nebula, true);
            nebula.nextStarburstBirthAt += interval;
        }
        if (elapsed_ >= nebula.starburstEndsAt || nebula.dust <= 1e-9) {
            nebula.starburstEndsAt = 0.0;
            nebula.nextStarburstBirthAt = 0.0;
        }
    }
}

void World::formStar(Nebula &nebula, bool starburst)
{
    // A Star needs a swarm to join.
    if (galaxies_.empty()) {
        return;
    }

    // Attach the new star to the nearest galaxy so it joins a swarm.
    std::size_t host = 0;
    double bestDistance = (galaxies_[0].center - nebula.position).lengthSquared();
    for (std::size_t i = 1; i < galaxies_.size(); ++i) {
        const double d = (galaxies_[i].center - nebula.position).lengthSquared();
        if (d < bestDistance) {
            bestDistance = d;
            host = i;
        }
    }
    Galaxy &galaxy = galaxies_[host];

    // Spend what the nebula has, not more: the last star can cost less than a
    // full unit and is correspondingly lighter.
    const double cost = config_.dust.starFormationDustCost;
    const double spend = std::min(cost, nebula.dust);
    if (spend <= 1e-9) {
        return;
    }
    const double massFraction = std::clamp(spend / cost, 0.25, 1.0);

    // Ordinary formation favors low masses. A Starburst puts more of its
    // births at the hot, luminous end of the same stellar mass range.
    const double massU = rng_.nextDouble();
    const double massRange = config_.maxStarMass - config_.minStarMass;
    const double fullMass = config_.minStarMass
        + (starburst ? massRange * std::sqrt(massU) : massRange * massU * massU);
    const double mass = std::max(config_.minStarMass * 0.5, fullMass * massFraction);

    const double angle = rng_.range(0.0, kTwoPi);
    const double offset = rng_.range(0.0, nebula.radius * (starburst ? 0.065 : 0.4));
    const Vec2 radial = unitFromAngle(angle);

    Star star;
    star.id = nextObjectId_++;
    star.position = nebula.position + radial * offset;
    star.bornInStarburst = starburst;
    star.mass = mass;
    star.age = 0.0;
    star.lifeExpectancy = computeStarLifespan(mass, config_);

    const double distance = std::max((star.position - galaxy.center).length(), 1e-9);
    const double circular = std::sqrt(kGravitationalConstant * galaxy.central.mass / distance);
    star.velocity = radial.perpendicular() * (circular * rng_.range(0.85, 1.0))
        + radial * (circular * rng_.range(-0.05, 0.05));

    if (config_.visualPrototype) {
        star.velocity += galaxy.velocity;
        sampleDiffuseStarlight(star, galaxy, galaxy.stars.size() + 1);
    }
    nebula.dust = std::max(nebula.dust - spend, 0.0);
    galaxy.stars.push_back(star);
    ++starsFormed_;

    Event formed{EventKind::StarFormed, tick_, star.id, star.position.x, star.position.y, star.mass, 0.0};
    events_.push_back(formed);

    if (nebula.dust <= 1e-9 && !nebula.depletedReported) {
        nebula.depletedReported = true;
        events_.push_back(Event{EventKind::NebulaDepleted, tick_, nebula.id, nebula.position.x, nebula.position.y, 0.0,
                                nebula.radius});
    }
}

bool World::spawnGalaxyFromNebula(std::size_t nebulaIndex)
{
    if (nebulaIndex >= nebulae_.size()) {
        return false;
    }
    Nebula &nebula = nebulae_[nebulaIndex];
    if (nebula.galaxySeeded) {
        return false;
    }
    const double spend = std::min(config_.dust.galaxyFormationDustCost, nebula.dust);
    if (spend <= 1e-9) {
        return false;
    }

    nebula.dust = std::max(nebula.dust - spend, 0.0);
    nebula.galaxySeeded = true;
    if (nebula.dust <= 1e-9 && !nebula.depletedReported) {
        nebula.depletedReported = true;
        events_.push_back(Event{EventKind::NebulaDepleted, tick_, nebula.id, nebula.position.x, nebula.position.y,
                                0.0, nebula.radius});
    }

    Galaxy galaxy;
    galaxy.id = nextObjectId_++;
    galaxy.center = nebula.position;
    const WorldBounds bounds = sizing_.bounds;
    galaxy.center.x = std::clamp(galaxy.center.x, bounds.minX, bounds.maxX);
    galaxy.center.y = std::clamp(galaxy.center.y, bounds.minY, bounds.maxY);
    galaxy.radius = std::max(sizing_.galaxyRadius * config_.dust.galaxyFormationRadiusFactor, 1.0);
    galaxy.morphology = GalaxyMorphology::Dwarf;
    galaxy.color = GalaxyColor::BlueWhite;
    galaxy.anchor = false;
    galaxy.name = "Condensate-" + std::to_string(galaxiesFormedDuringRun_);

    // Inherit the bulk motion of the nearest galaxy so the new body moves with
    // its neighbourhood instead of standing still.
    {
        double best = std::numeric_limits<double>::infinity();
        const Galaxy *host = nullptr;
        for (const Galaxy &existing : galaxies_) {
            const double d = (existing.center - galaxy.center).lengthSquared();
            if (d < best) {
                best = d;
                host = &existing;
            }
        }
        if (host != nullptr) {
            galaxy.velocity = host->velocity;
        }
    }

    galaxy.central.id = nextObjectId_++;
    galaxy.central.type = CentralMassType::DenseCore;
    galaxy.central.mass = std::max(
        config_.dust.galaxyFormationCentralMass,
        spend * config_.dust.galaxyFormationCentralMassPerDust);
    galaxy.central.position = galaxy.center;

    const double escape = std::sqrt(2.0 * kGravitationalConstant * galaxy.central.mass / galaxy.radius);
    const std::uint64_t starterStars = config_.dust.galaxyFormationStarterStars;
    galaxy.stars.reserve(static_cast<std::size_t>(starterStars));
    for (std::uint64_t s = 0; s < starterStars; ++s) {
        Star star;
        star.id = nextObjectId_++;
        const double radiusFraction = std::sqrt(rng_.nextDouble());
        const double r = std::max(galaxy.radius * radiusFraction, 0.01 * galaxy.radius);
        const Vec2 radial = unitFromAngle(rng_.range(0.0, kTwoPi));
        star.position = galaxy.center + radial * r;

        const double circular = std::sqrt(kGravitationalConstant * galaxy.central.mass / r);
        star.velocity = radial.perpendicular() * (circular * rng_.range(0.85, 1.0))
            + radial * (circular * rng_.range(-0.05, 0.05));
        const double speed = star.velocity.length();
        if (speed >= escape && speed > 0.0) {
            star.velocity = star.velocity * (0.9 * escape / speed);
        }
        if (config_.visualPrototype)
            star.velocity += galaxy.velocity;

        const double massU = rng_.nextDouble();
        star.mass = config_.minStarMass
            + (config_.maxStarMass - config_.minStarMass) * massU * massU;
        star.age = 0.0;
        star.lifeExpectancy = computeStarLifespan(star.mass, config_);
        if (config_.visualPrototype)
            sampleDiffuseStarlight(star, galaxy, starterStars);
        galaxy.stars.push_back(star);
    }

    const Vec2 center = galaxy.center;
    const double mass = galaxy.central.mass;
    const double radius = galaxy.radius;
    galaxies_.push_back(std::move(galaxy));
    ++galaxiesFormedDuringRun_;

    events_.push_back(Event{EventKind::GalaxyFormed, tick_, galaxies_.back().id, center.x, center.y, mass, radius});
    return true;
}

namespace {

// Flag stars an encounter has unbound, emitting exactly one event per star.
void markFlungStars(Galaxy &galaxy, std::uint64_t tick, std::vector<Event> &events, double stars, bool inertial)
{
    const double gm = kGravitationalConstant * galaxy.central.mass;
    for (Star &star : galaxy.stars) {
        if (star.flung) {
            continue;
        }
        const double distance = std::max((star.position - galaxy.central.position).length(), 1e-9);
        const Vec2 velocity = inertial ? star.velocity - galaxy.velocity : star.velocity;
        const double energy = 0.5 * velocity.lengthSquared() - gm / distance
            - kGravitationalConstant * stars / std::hypot(distance, galaxy.radius * 0.42);
        if (energy < 0.0) {
            continue;
        }
        star.flung = true;
        events.push_back(Event{EventKind::StarFlung, tick, star.id, star.position.x, star.position.y,
                               star.mass, 0.0});
    }
}

Vec2 softenedPull(Vec2 delta, double mass, double softening)
{
    const double distanceSquared = delta.lengthSquared() + softening * softening;
    return delta * (kGravitationalConstant * mass
                    / (distanceSquared * std::sqrt(distanceSquared)));
}

// A snapshot keeps force evaluation independent of swarm iteration order.
struct GalacticField {
    Vec2 position;
    double coreMass;
    double stellarMass;
    double coreScaleSquared;
    double stellarScaleSquared;

    Vec2 pull(Vec2 starPosition) const
    {
        const Vec2 delta = position - starPosition;
        const double distanceSquared = delta.lengthSquared();
        const double coreDistance = distanceSquared + coreScaleSquared;
        const double stellarDistance = distanceSquared + stellarScaleSquared;
        return delta * (kGravitationalConstant *
            (coreMass / (coreDistance * std::sqrt(coreDistance))
             + stellarMass / (stellarDistance * std::sqrt(stellarDistance))));
    }
};

void applyTide(Galaxy &host, const Galaxy &visitor, double softening, double timestep)
{
    const Vec2 bulkPull = softenedPull(visitor.center - host.center, visitor.central.mass, softening);
    for (Star &star : host.stars) {
        const Vec2 pull = softenedPull(visitor.center - star.position, visitor.central.mass, softening);
        star.velocity += (pull - bulkPull) * timestep;
    }
}

// A visitor can strip a star when the new orbit is substantially more bound
// than the old orbit. The energy margin prevents repeated swaps in overlap.
// Compare binding in each centre's rest frame.
void captureStars(Galaxy &host, Galaxy &visitor, std::uint64_t tick, std::vector<Event> &events,
                  double hostStars, double visitorStars, bool inertial)
{
    const double reachSquared = visitor.radius * visitor.radius;
    auto remaining = std::remove_if(host.stars.begin(), host.stars.end(), [&](const Star &star) {
        const double distanceSquared = (star.position - visitor.center).lengthSquared();
        if (distanceSquared >= reachSquared) {
            return false;
        }
        const Vec2 oldVelocity = inertial ? star.velocity - host.velocity : star.velocity;
        const Vec2 velocity = oldVelocity + host.velocity - visitor.velocity;
        const double softening = std::max(1.0, visitor.radius * 0.02);
        const double binding = kGravitationalConstant * visitor.central.mass
            / std::sqrt(distanceSquared + softening * softening)
            + kGravitationalConstant * visitorStars
                / std::hypot(std::sqrt(distanceSquared), visitor.radius * 0.42);
        const double oldSoftening = std::max(1.0, host.radius * 0.02);
        const double oldDistance = (star.position - host.center).length();
        const double oldBinding = kGravitationalConstant * host.central.mass / std::hypot(oldDistance, oldSoftening)
            + kGravitationalConstant * hostStars / std::hypot(oldDistance, host.radius * 0.42);
        const double newEnergy = 0.5 * velocity.lengthSquared() - binding;
        const double oldEnergy = 0.5 * oldVelocity.lengthSquared() - oldBinding;
        if (newEnergy >= std::min(-0.2 * binding, oldEnergy - 0.25 * binding)) {
            return false;
        }
        Star captured = star;
        if (!inertial)
            captured.velocity = velocity;
        captured.flung = false;
        visitor.stars.push_back(captured);
        events.push_back(Event{EventKind::StarCaptured, tick, captured.id, captured.position.x,
                               captured.position.y, captured.mass, 0.0});
        return true;
    });
    host.stars.erase(remaining, host.stars.end());
}

} // namespace

void World::stepRemnants(double dtSeconds)
{
    for (Galaxy &galaxy : galaxies_) {
        // Fade supernova dust clouds; they never add dust back.
        for (SupernovaRemnant &remnant : galaxy.remnants) {
            remnant.age += dtSeconds;
        }
        galaxy.remnants.erase(
            std::remove_if(galaxy.remnants.begin(), galaxy.remnants.end(),
                           [](const SupernovaRemnant &r) { return !r.alive(); }),
            galaxy.remnants.end());
    }
}

void World::stepGalaxyDynamics(double dtSeconds)
{
    const std::size_t count = galaxies_.size();
    std::vector<char> removed(count, 0);
    const bool physical = config_.visualPrototype;
    std::vector<double> stars(count);
    if (physical) {
        for (std::size_t i = 0; i < count; ++i)
            stars[i] = stellarMass(galaxies_[i]);
    }

    if (count >= 2) {
        for (std::size_t i = 0; i < count; ++i) {
            if (removed[i]) {
                continue;
            }
            for (std::size_t j = i + 1; j < count; ++j) {
                if (removed[j]) {
                    continue;
                }
                Galaxy &a = galaxies_[i];
                Galaxy &b = galaxies_[j];
                const Vec2 delta = b.center - a.center;
                const double r2 = delta.lengthSquared();
                // Softening keeps a close pair from producing a slingshot that
                // a 1/120 s step cannot integrate.
                const double softening = std::max(0.5 * (a.radius + b.radius), 1.0);
                const double massA = a.central.mass + stars[i];
                const double massB = b.central.mass + stars[j];
                const Vec2 pullA = softenedPull(delta, massB, softening);
                const Vec2 pullB = softenedPull(delta * -1.0, massA, softening);
                a.velocity += pullA * dtSeconds;
                b.velocity += pullB * dtSeconds;

                const double encounterRadius =
                    config_.galaxyEncounterRadiusFactor * (a.radius + b.radius);
                const std::pair<std::uint64_t, std::uint64_t> key{std::min(a.id, b.id),
                                                                 std::max(a.id, b.id)};
                const bool inContact = encounterRadius > 0.0 && r2 <= encounterRadius * encounterRadius;
                auto it = std::find_if(activeEncounters_.begin(), activeEncounters_.end(),
                                       [&key](const Encounter &encounter) { return encounter.galaxies == key; });
                if (!inContact) {
                    if (it != activeEncounters_.end()) {
                        activeEncounters_.erase(it);
                    }
                    continue;
                }
                const Vec2 midpoint = a.center + delta * 0.5;
                if (it == activeEncounters_.end()) {
                    activeEncounters_.push_back(Encounter{key, {}});
                    it = std::prev(activeEncounters_.end());
                    events_.push_back(Event{EventKind::GalaxyCollision, tick_, key.first,
                                            midpoint.x, midpoint.y, 0.0, encounterRadius});
                }
                triggerStarbursts(*it, midpoint);

                a.lastEncounterTick = tick_;
                b.lastEncounterTick = tick_;
                const double span = a.radius + b.radius;
                const double mergeRadius = config_.galaxyMergeRadiusFactor * span;
                bool coalesced = mergeRadius > 0.0 && r2 <= mergeRadius * mergeRadius;
                if (physical) {
                    const double pairMass = massA + massB;
                    const Vec2 relativeVelocity = b.velocity - a.velocity;
                    const double escapeSquared = 2.0 * kGravitationalConstant * pairMass
                        / std::sqrt(r2 + softening * softening);
                    const bool bound = relativeVelocity.lengthSquared() < escapeSquared;
                    // Approximate dynamical friction from an unresolved wake.
                    // Apply opposite impulses so the pair retains its momentum.
                    if (mergeRadius > 0.0 && bound) {
                        const double overlap = 1.0 - std::sqrt(r2) / encounterRadius;
                        const double decay = 1.0 - std::exp(-dtSeconds * 0.65 * overlap);
                        a.velocity += relativeVelocity * (decay * massB / pairMass);
                        b.velocity -= relativeVelocity * (decay * massA / pairMass);
                    }
                    const double coreContact = std::min(mergeRadius, std::max(2.0, span * 0.018));
                    coalesced = bound && mergeRadius > 0.0 && r2 <= coreContact * coreContact
                        && (b.velocity - a.velocity).lengthSquared() <= 0.04 * escapeSquared;
                } else {
                    const double tidalStep = config_.galaxyEncounterBoost * dtSeconds;
                    applyTide(a, b, softening, tidalStep);
                    applyTide(b, a, softening, tidalStep);
                }
                markFlungStars(a, tick_, events_, stars[i], physical);
                markFlungStars(b, tick_, events_, stars[j], physical);

                if (coalesced) {
                    // The physical path reaches this branch only after the
                    // cores spiral together. Keep every Star's world velocity
                    // and position while switching to the common barycentre.
                    const double pairMass = massA + massB;
                    const Vec2 mid = a.center + delta * (massB / pairMass);
                    const Vec2 previousVelocityA = a.velocity;
                    const Vec2 previousVelocityB = b.velocity;
                    a.velocity = (a.velocity * massA + b.velocity * massB) / pairMass;
                    a.central.mass += b.central.mass;
                    a.center = mid;
                    a.central.position = mid;

                    if (!physical) {
                        for (Star &star : a.stars)
                            star.velocity += previousVelocityA - a.velocity;
                    }
                    const double flingReach = std::max(a.radius, b.radius) * 2.0;
                    for (Star &star : b.stars) {
                        const Vec2 away = star.position - mid;
                        const double distance = std::max(away.length(), 1e-9);
                        const double falloff = std::clamp(1.0 - distance / std::max(flingReach, 1e-9), 0.0, 1.0);
                        if (!physical) {
                            star.velocity += previousVelocityB - a.velocity
                                + away.normalized() * (config_.galaxyMergeFlingImpulse * falloff);
                        }
                        a.stars.push_back(star);
                    }
                    a.radius = std::hypot(a.radius, b.radius);
                    stars[i] += stars[j];
                    b.stars.clear();
                    for (const SupernovaRemnant &remnant : b.remnants) {
                        a.remnants.push_back(remnant);
                    }
                    b.remnants.clear();
                    b.central.mass = 0.0;
                    removed[j] = 1;
                    ++galaxyMerges_;
                    events_.push_back(
                        Event{EventKind::GalaxyMerged, tick_, a.id, mid.x, mid.y, pairMass, encounterRadius});
                } else {
                    captureStars(a, b, tick_, events_, stars[i], stars[j], physical);
                    captureStars(b, a, tick_, events_, stars[j], stars[i], physical);
                }
            }
        }
    }

    // Move every surviving galaxy and keep its central mass at its centre.
    for (Galaxy &galaxy : galaxies_) {
        const double speed = galaxy.velocity.length();
        if (!physical && speed > config_.galaxyMaxSpeed && speed > 0.0) {
            galaxy.velocity = galaxy.velocity * (config_.galaxyMaxSpeed / speed);
        }
        galaxy.center += galaxy.velocity * dtSeconds;
        galaxy.central.position = galaxy.center;
    }

    if (std::find(removed.begin(), removed.end(), 1) != removed.end()) {
        compactRemovedGalaxies(removed);
    }
}

void World::compactRemovedGalaxies(const std::vector<char> &removed)
{
    std::vector<Galaxy> kept;
    kept.reserve(galaxies_.size());
    for (std::size_t i = 0; i < galaxies_.size() && i < removed.size(); ++i) {
        if (!removed[i]) {
            kept.push_back(std::move(galaxies_[i]));
        }
    }
    galaxies_.swap(kept);

    // Forget encounters that involved a galaxy that no longer exists.
    activeEncounters_.erase(
        std::remove_if(activeEncounters_.begin(), activeEncounters_.end(),
                       [this](const Encounter &encounter) {
                           const auto exists = [this](std::uint64_t id) {
                               for (const Galaxy &galaxy : galaxies_) {
                                   if (galaxy.id == id) {
                                       return true;
                                   }
                               }
                               return false;
                           };
                           return !exists(encounter.galaxies.first) || !exists(encounter.galaxies.second);
                       }),
        activeEncounters_.end());

    updateBlackHoleHosts();
}

BlackHole *World::spawnBlackHoleAtMass(double mass, const Vec2 &position, const Galaxy &galaxy)
{
    if (!config_.enableBlackHoles || blackHoles_.size() >= config_.maxBlackHoles) {
        return nullptr;
    }
    BlackHole hole;
    hole.id = nextObjectId_++;
    hole.mass = std::clamp(mass, config_.blackHoleMinMass, config_.blackHoleMaxMass);
    hole.position = position;
    hole.velocity = galaxy.velocity
        + unitFromAngle(rng_.range(0.0, kTwoPi)) * config_.blackHoleInitialDriftSpeed;
    hole.hostGalaxyId = galaxy.id;
    hole.originGalaxyId = galaxy.id;
    blackHoles_.push_back(hole);
    ++blackHolesFormed_;
    events_.push_back(Event{EventKind::BlackHoleFormed, tick_, hole.id, hole.position.x, hole.position.y,
                            hole.mass, blackHoleCaptureRadius(hole, config_)});
    return &blackHoles_.back();
}

BlackHole *World::spawnBlackHole(const Star &progenitor, const Galaxy &galaxy)
{
    return spawnBlackHoleAtMass(progenitor.mass * config_.blackHoleSeedMassFactor, progenitor.position, galaxy);
}

void World::feedBlackHole(BlackHole &blackHole, double mass, double gainCap)
{
    if (mass <= 0.0) {
        return;
    }
    const double gain = std::min(mass * config_.blackHoleFeedGain, gainCap);
    blackHole.mass = std::min(blackHole.mass + gain, config_.blackHoleMaxMass);
    blackHole.secondsSinceMeal = 0.0;
}

void World::absorbGalaxy(BlackHole &blackHole, Galaxy &galaxy, std::size_t /*galaxyIndex*/)
{
    double stellarMass = 0.0;
    for (const Star &star : galaxy.stars) {
        stellarMass += star.mass;
    }
    feedBlackHole(blackHole, stellarMass + galaxy.central.mass, config_.blackHoleMaxGainPerGalaxy);
    ++blackHole.consumedGalaxies;
    ++galaxiesConsumed_;
    events_.push_back(Event{EventKind::GalaxyConsumed, tick_, galaxy.id, galaxy.center.x, galaxy.center.y,
                            stellarMass + galaxy.central.mass, galaxy.radius});
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.central.mass = 0.0;
    galaxy.velocity = Vec2{};
}

void World::collapseCentralMasses()
{
    if (config_.blackHoleCentralCollapseSeconds < 0.0
        || elapsed_ < config_.blackHoleCentralCollapseSeconds) {
        return;
    }
    for (Galaxy &galaxy : galaxies_) {
        if (galaxy.centralCollapsed) {
            continue;
        }
        if (config_.blackHoleCentralCollapseRequiresBlackHoleType
            && galaxy.central.type != CentralMassType::BlackHole) {
            continue;
        }
        if (blackHoles_.size() >= config_.maxBlackHoles) {
            return;
        }
        if (galaxy.central.mass < 2.0 * config_.blackHoleMinMass) {
            continue;
        }
        BlackHole hole;
        hole.id = nextObjectId_++;
        hole.mass = std::clamp(galaxy.central.mass * config_.blackHoleCentralCollapseMassFraction,
                               config_.blackHoleMinMass, config_.blackHoleMaxMass);
        hole.position = galaxy.central.position;
        hole.velocity = galaxy.velocity
            + unitFromAngle(rng_.range(0.0, kTwoPi)) * config_.blackHoleInitialDriftSpeed;
        hole.hostGalaxyId = galaxy.id;
        hole.originGalaxyId = galaxy.id;
        // Mass is conserved: the galaxy's remaining core keeps what the hole
        // did not take.
        galaxy.central.mass = std::max(galaxy.central.mass - hole.mass, config_.blackHoleMinMass);
        galaxy.centralCollapsed = true;
        blackHoles_.push_back(hole);
        ++blackHolesFormed_;
        events_.push_back(Event{EventKind::BlackHoleFormed, tick_, hole.id, hole.position.x, hole.position.y,
                                hole.mass, blackHoleCaptureRadius(hole, config_)});
    }
}

void World::updateBlackHoleHosts()
{
    for (BlackHole &hole : blackHoles_) {
        hole.hostGalaxyId = 0;
        for (const Galaxy &galaxy : galaxies_) {
            if ((hole.position - galaxy.center).lengthSquared()
                <= galaxy.radius * galaxy.radius) {
                hole.hostGalaxyId = galaxy.id;
                break;
            }
        }
    }
}

void World::stepBlackHoles(double dtSeconds)
{
    if (blackHoles_.empty()) {
        return;
    }

    // --- Drift: galaxy gravity curves each hole's path ---------------------
    for (BlackHole &hole : blackHoles_) {
        Vec2 accel{0.0, 0.0};
        for (const Galaxy &galaxy : galaxies_) {
            const Vec2 delta = galaxy.center - hole.position;
            const double soft = std::max(0.25 * galaxy.radius, 20.0);
            const double denom = delta.lengthSquared() + soft * soft;
            const double inv = 1.0 / std::sqrt(denom);
            accel += delta
                * (kGravitationalConstant * galaxy.central.mass * config_.blackHoleGalaxyPull * inv * inv
                   * inv);
        }
        hole.velocity += accel * dtSeconds;
        const double speed = hole.velocity.length();
        if (speed > config_.blackHoleMaxSpeed && speed > 0.0) {
            hole.velocity = hole.velocity * (config_.blackHoleMaxSpeed / speed);
        }
        hole.position += hole.velocity * dtSeconds;
        hole.age += dtSeconds;
        hole.secondsSinceMeal += dtSeconds;
    }

    // --- A hole reaching a galaxy's core swallows the whole galaxy ---------
    std::vector<char> galaxyRemoved(galaxies_.size(), 0);
    bool anyGalaxyConsumed = false;
    for (std::size_t gi = 0; gi < galaxies_.size(); ++gi) {
        Galaxy &galaxy = galaxies_[gi];
        for (BlackHole &hole : blackHoles_) {
            // A hole never eats the galaxy that made it; it feeds on its stars.
            if (hole.originGalaxyId == galaxy.id) {
                continue;
            }
            const double swallowRadius = galaxy.radius * config_.blackHoleGalaxySwallowFactor;
            if ((hole.position - galaxy.center).lengthSquared() > swallowRadius * swallowRadius) {
                continue;
            }
            absorbGalaxy(hole, galaxy, gi);
            galaxyRemoved[gi] = 1;
            anyGalaxyConsumed = true;
            break;
        }
    }
    if (anyGalaxyConsumed) {
        compactRemovedGalaxies(galaxyRemoved);
    }

    // --- Capture: stars inside the scaled capture radius are consumed ------
    for (Galaxy &galaxy : galaxies_) {
        std::vector<char> eaten(galaxy.stars.size(), 0);
        bool anyEaten = false;
        for (BlackHole &hole : blackHoles_) {
            const double capture = blackHoleCaptureRadius(hole, config_);
            const double reach = galaxy.radius + capture;
            if ((hole.position - galaxy.center).lengthSquared() > reach * reach) {
                continue;
            }
            for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
                if (eaten[s]) {
                    continue;
                }
                Star &star = galaxy.stars[s];
                if ((star.position - hole.position).lengthSquared() > capture * capture) {
                    continue;
                }
                eaten[s] = 1;
                anyEaten = true;
                feedBlackHole(hole, star.mass, config_.blackHoleMaxGainPerMeal);
                ++hole.consumedStars;
                ++starsConsumed_;
                events_.push_back(Event{EventKind::StarConsumed, tick_, star.id, hole.position.x,
                                        hole.position.y, star.mass, capture});
            }
        }
        if (anyEaten) {
            std::vector<Star> survivors;
            survivors.reserve(galaxy.stars.size());
            for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
                if (!eaten[s]) {
                    survivors.push_back(galaxy.stars[s]);
                }
            }
            galaxy.stars.swap(survivors);
        }
    }

    // --- Idle shrinkage and dissipation ------------------------------------
    for (std::size_t i = 0; i < blackHoles_.size();) {
        BlackHole &hole = blackHoles_[i];
        if (hole.secondsSinceMeal > config_.blackHoleIdleSeconds) {
            hole.mass = std::max(hole.mass - config_.blackHoleShrinkPerSecond * dtSeconds,
                                 config_.blackHoleMinMass);
        }
        const bool starved = hole.secondsSinceMeal > config_.blackHoleDissipateIdleSeconds
            && hole.mass <= config_.blackHoleMinMass * (1.0 + 1e-9);
        if (starved) {
            events_.push_back(Event{EventKind::BlackHoleDissipated, tick_, hole.id, hole.position.x,
                                    hole.position.y, hole.mass, blackHoleCaptureRadius(hole, config_)});
            blackHoles_.erase(blackHoles_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }

    updateBlackHoleHosts();
}

void World::stepSwarms(double dtSeconds)
{
    const bool physical = config_.visualPrototype;
    std::vector<GalacticField> fields;
    std::vector<double> holeScales;
    if (physical) {
        fields.reserve(galaxies_.size());
        for (const Galaxy &galaxy : galaxies_) {
            const double coreScale = std::max(1.0, galaxy.radius * 0.02);
            const double stellarScale = std::max(1.0, galaxy.radius * 0.42);
            fields.push_back({galaxy.central.position, galaxy.central.mass, stellarMass(galaxy),
                coreScale * coreScale, stellarScale * stellarScale});
        }
        holeScales.reserve(blackHoles_.size());
        for (const BlackHole &hole : blackHoles_)
            holeScales.push_back(std::max(blackHoleCaptureRadius(hole, config_), 1.0));
    }
    for (Galaxy &galaxy : galaxies_) {
        const Vec2 center = galaxy.central.position;
        const double gm = kGravitationalConstant * galaxy.central.mass;
        // Finite-size core: softening removes the 1/r^2 singularity so a star
        // on a near-radial plunge cannot be flung out by one bad timestep.
        const double softening = std::max(0.02 * galaxy.radius, 1.0);
        const double softeningSquared = softening * softening;

        // Black holes in this neighbourhood add their own pull, which is what
        // drags stars into the capture radius.
        std::vector<const BlackHole *> nearbyHoles;
        for (const BlackHole &hole : blackHoles_) {
            const double reach = galaxy.radius + 8.0 * blackHoleCaptureRadius(hole, config_);
            if (!physical && (hole.position - galaxy.center).lengthSquared() <= reach * reach) {
                nearbyHoles.push_back(&hole);
            }
        }

        for (Star &star : galaxy.stars) {
            if (physical) {
                Vec2 acceleration;
                for (const GalacticField &field : fields)
                    acceleration += field.pull(star.position);
                for (std::size_t i = 0; i < blackHoles_.size(); ++i) {
                    const BlackHole &hole = blackHoles_[i];
                    acceleration += softenedPull(hole.position - star.position, hole.mass, holeScales[i]);
                }
                star.velocity += acceleration * dtSeconds;
                star.position += star.velocity * dtSeconds;
                star.age += dtSeconds;
                continue;
            }
            const Vec2 delta = star.position - center;
            const double r2 = delta.lengthSquared();
            if (r2 > 1e-18) {
                // Symplectic (semi-implicit) Euler keeps orbits stable enough
                // for a wallpaper without a full n-body integrator.
                const double denom = r2 + softeningSquared;
                const Vec2 accel = delta * (-gm / (denom * std::sqrt(denom)));
                star.velocity += accel * dtSeconds;
            }
            for (const BlackHole *hole : nearbyHoles) {
                const Vec2 toHole = star.position - hole->position;
                const double d2 = toHole.lengthSquared();
                if (d2 <= 1e-18) {
                    continue;
                }
                const double holeSoft = std::max(blackHoleCaptureRadius(*hole, config_), 1.0);
                const double denom = d2 + holeSoft * holeSoft;
                star.velocity +=
                    toHole * (-kGravitationalConstant * hole->mass / (denom * std::sqrt(denom)))
                    * dtSeconds;
            }
            star.position += (star.velocity + galaxy.velocity) * dtSeconds;
            star.age += dtSeconds;
        }

        // Stellar evolution: age AND size decide, never a schedule.
        std::vector<std::size_t> doomed;
        for (std::size_t i = 0; i < galaxy.stars.size(); ++i) {
            const Star &star = galaxy.stars[i];
            if (star.lifeExpectancy > 0.0 && star.mass >= config_.massiveStarMassThreshold
                && star.age >= star.lifeExpectancy) {
                doomed.push_back(i);
            }
        }
        if (doomed.empty()) {
            continue;
        }

        std::vector<char> doomedFlag(galaxy.stars.size(), 0);
        for (std::size_t idx : doomed) {
            doomedFlag[idx] = 1;
        }

        const double blastRadius = std::max(galaxy.radius * config_.supernovaBlastRadiusFactor, 1.0);

        // Blow nearby stars away with an outward impulse.
        for (std::size_t idx : doomed) {
            const Vec2 origin = galaxy.stars[idx].position;
            for (std::size_t i = 0; i < galaxy.stars.size(); ++i) {
                if (doomedFlag[i]) {
                    continue;
                }
                Star &star = galaxy.stars[i];
                const Vec2 away = star.position - origin;
                const double distance = away.length();
                if (distance <= 1e-9 || distance > blastRadius) {
                    continue;
                }
                const double falloff = 1.0 - distance / blastRadius;
                const double kick = config_.supernovaImpulse * (0.35 + 0.65 * falloff);
                star.velocity += away.normalized() * kick;
            }
        }

        // Real state transition: the massive star is gone, a fading visual dust
        // cloud takes its place, and events describe both. The most massive
        // progenitors leave a black hole behind (#8).
        for (std::size_t idx : doomed) {
            const Star &star = galaxy.stars[idx];

            SupernovaRemnant remnant;
            remnant.id = nextObjectId_++;
            remnant.position = star.position;
            remnant.radius = blastRadius * 0.5;
            remnant.age = 0.0;
            remnant.lifetime = config_.supernovaRemnantLifetime;
            galaxy.remnants.push_back(remnant);

            events_.push_back(Event{EventKind::StarSupernova, tick_, star.id, star.position.x, star.position.y,
                                    star.mass, blastRadius});
            events_.push_back(Event{EventKind::SupernovaDustCloud, tick_, remnant.id, star.position.x, star.position.y,
                                    star.mass, remnant.radius});
            ++supernovaCount_;

            if (config_.enableBlackHoles && star.mass >= config_.blackHoleStarMassThreshold) {
                spawnBlackHole(star, galaxy);
            }
        }

        std::vector<Star> survivors;
        survivors.reserve(galaxy.stars.size() - doomed.size());
        for (std::size_t i = 0; i < galaxy.stars.size(); ++i) {
            if (!doomedFlag[i]) {
                survivors.push_back(galaxy.stars[i]);
            }
        }
        galaxy.stars.swap(survivors);
    }
}

void World::stepStarMergers(double dtSeconds)
{
    if (!config_.enableStarMergers || !config_.enableBlackHoles || cycle_.endgameReached()) {
        return;
    }
    // Defer the whole route so the first hole never appears in the opening
    // minutes (#27). This is per-universe cycle time, not lifetime time.
    if (cycle_.elapsedInCycle() < config_.starMergerStartSeconds) {
        return;
    }
    if (blackHoles_.size() >= config_.maxBlackHoles) {
        return;
    }

    for (Galaxy &galaxy : galaxies_) {
        if (galaxy.stars.size() < 2) {
            continue;
        }
        const double reach = std::max(config_.starMergerRadiusFactor * galaxy.radius,
                                      config_.starMergerRadiusMin);
        if (!(reach > 0.0)) {
            continue;
        }
        const double reachSquared = reach * reach;
        const double inspiralReach = std::max(reach, config_.starMergerInspiralRadiusFactor * galaxy.radius);
        const double inspiralReachSquared = inspiralReach * inspiralReach;

        // Only massive, evolved stars can merge, so the candidate set is
        // already small; bucket it spatially so the scan is neighbourhood
        // bound, never a global O(n^2) pass.
        std::vector<std::size_t> candidates;
        candidates.reserve(galaxy.stars.size());
        for (std::size_t i = 0; i < galaxy.stars.size(); ++i) {
            const Star &star = galaxy.stars[i];
            if (star.mass >= config_.starMergerMinMass
                && star.age >= config_.starMergerMinAgeSeconds) {
                candidates.push_back(i);
            }
        }
        if (candidates.size() < 2) {
            continue;
        }

        const auto cellKey = [](long long cx, long long cy) {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(cx))) << 32)
                | static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(cy)));
        };
        const auto cellOf = [inspiralReach](double value) {
            return static_cast<long long>(std::floor(value / inspiralReach));
        };

        std::unordered_map<std::uint64_t, std::vector<std::size_t>> buckets;
        for (std::size_t idx : candidates) {
            const Star &star = galaxy.stars[idx];
            buckets[cellKey(cellOf(star.position.x), cellOf(star.position.y))].push_back(idx);
        }

        std::vector<char> merged(galaxy.stars.size(), 0);
        bool anyMerged = false;
        const double settle = std::clamp(dtSeconds / std::max(config_.starMergerInspiralSeconds, 1e-6),
                                         0.0, 0.5);

        for (std::size_t idx : candidates) {
            if (merged[idx]) {
                continue;
            }
            const long long cx = cellOf(galaxy.stars[idx].position.x);
            const long long cy = cellOf(galaxy.stars[idx].position.y);
            bool mergedThis = false;
            for (int dy = -1; dy <= 1 && !mergedThis; ++dy) {
                for (int dx = -1; dx <= 1 && !mergedThis; ++dx) {
                    const auto it = buckets.find(cellKey(cx + dx, cy + dy));
                    if (it == buckets.end()) {
                        continue;
                    }
                    for (std::size_t j : it->second) {
                        if (j <= idx || merged[j]) {
                            continue;
                        }
                        Star &a = galaxy.stars[idx];
                        Star &b = galaxy.stars[j];
                        if (b.mass < config_.starMergerMinMass) {
                            continue;
                        }
                        const Vec2 delta = b.position - a.position;
                        const double separationSquared = delta.lengthSquared();
                        if (separationSquared > inspiralReachSquared) {
                            continue;
                        }
                        const double combinedMass = a.mass + b.mass;
                        if (combinedMass < config_.blackHoleStarMassThreshold) {
                            continue;
                        }

                        if (separationSquared > reachSquared) {
                            // Dynamical friction: the pair sinks together until
                            // it crosses the capture reach. This is what makes
                            // a mid-run first hole possible with a small,
                            // physical capture radius.
                            const Vec2 mid = a.position + delta * 0.5;
                            a.position += (mid - a.position) * settle;
                            b.position += (mid - b.position) * settle;
                            continue;
                        }

                        merged[idx] = 1;
                        merged[j] = 1;
                        mergedThis = true;
                        anyMerged = true;
                        const Vec2 position = a.position + delta * 0.5;
                        ++starMergers_;
                        events_.push_back(Event{EventKind::StarMerged, tick_, a.id, position.x, position.y,
                                                combinedMass, std::sqrt(separationSquared)});
                        // The merged pair collapses straight into a hole: the
                        // combined mass crossing the threshold is the birth.
                        spawnBlackHoleAtMass(combinedMass * config_.blackHoleSeedMassFactor, position, galaxy);
                        break;
                    }
                }
            }
        }

        if (anyMerged) {
            std::vector<Star> survivors;
            survivors.reserve(galaxy.stars.size());
            for (std::size_t i = 0; i < galaxy.stars.size(); ++i) {
                if (!merged[i]) {
                    survivors.push_back(galaxy.stars[i]);
                }
            }
            galaxy.stars.swap(survivors);
        }
    }
}

void World::step()
{
    step(kFixedTimestepSeconds);
}

void World::step(double dtSeconds)
{
    if (dtSeconds <= 0.0) {
        return;
    }
    if (galaxies_.empty() && blackHoles_.empty()) {
        return;
    }

    ++tick_;
    elapsed_ += dtSeconds;
    const std::size_t eventsBefore = events_.size();

    stepRemnants(dtSeconds);
    collapseCentralMasses();
    if (config_.enableGalaxyDynamics) {
        stepGalaxyDynamics(dtSeconds);
    } else {
        for (Galaxy &galaxy : galaxies_) {
            galaxy.central.position = galaxy.center;
        }
    }
    stepSwarms(dtSeconds);
    if (config_.enableStarMergers) {
        stepStarMergers(dtSeconds);
    }
    if (config_.enableBlackHoles) {
        stepBlackHoles(dtSeconds);
    }

    // Dust-gated star formation: rare, and impossible without dust (#6).
    if (config_.dust.starFormationMeanIntervalSeconds > 0.0) {
        // #28: normalize the consumption rate to the dust budget. The seeded
        // budget scales with the covered area, so a constant attempt rate would
        // drain a small display proportionally faster. Scaling the interval by
        // referenceArea/coveredArea keeps the fraction spent per second fixed.
        double interval = config_.dust.starFormationMeanIntervalSeconds;
        const double referenceArea = config_.dust.starFormationReferenceArea;
        if (referenceArea > 0.0 && sizing_.coveredArea > 0.0) {
            interval *= referenceArea / sizing_.coveredArea;
        }
        double probability = dtSeconds / interval;
        probability = std::min(probability, 1.0);
        if (rng_.nextDouble() < probability) {
            tryFormStar();
        }
    }

    stepStarbursts();

    // One-hour cycle: phases, dust depletion, endgame and big-bang restart.
    if (cycle_.advance(dtSeconds, *this)) {
        restartUniverse();
    }

    // Nothing records the tick itself: tick() is the record of time. Count
    // what this step appended, then keep the log bounded.
    eventsAppended_ += static_cast<std::uint64_t>(events_.size() - eventsBefore);
    trimEvents();
}

void World::trimEvents()
{
    if (events_.size() > kMaxEventLogEntries) {
        events_.erase(events_.begin(), events_.end() - static_cast<std::ptrdiff_t>(kMaxEventLogEntries));
    }
}

std::vector<Event> World::eventsSince(EventCursor cursor) const
{
    // Sequence numbers count every event ever appended, so the oldest event
    // still in the log has the number of all the events dropped before it.
    const std::uint64_t oldest = eventsAppended_ - static_cast<std::uint64_t>(events_.size());
    const std::uint64_t from = std::max(cursor, oldest);
    std::vector<Event> recent;
    if (from >= eventsAppended_) {
        return recent;
    }
    recent.reserve(static_cast<std::size_t>(eventsAppended_ - from));
    for (std::uint64_t sequence = from; sequence < eventsAppended_; ++sequence) {
        recent.push_back(events_[static_cast<std::size_t>(sequence - oldest)]);
    }
    return recent;
}

void World::restartUniverse()
{
    // A new universe derives its seed deterministically from the previous seed
    // and the completed cycle, so a restart is reproducible (#13).
    const std::uint64_t nextSeed = deriveCycleSeed(seed_, cycle_.cycleIndex() + 1);
    const std::uint64_t keepTick = tick_;
    const double keepElapsed = elapsed_;

    Cycle continued = cycle_;
    // The log carries into the new universe, and so does the count behind
    // every EventCursor: a reader keeps its place across the big bang.
    std::vector<Event> carried = std::move(events_);
    const std::uint64_t carriedCount = eventsAppended_;

    World fresh = generate(topology_, nextSeed, config_);
    fresh.tick_ = keepTick;
    fresh.elapsed_ = keepElapsed;
    fresh.cycle_ = continued;
    fresh.cycle_.beginCycle(); // fresh universe: dust-filled opening again
    fresh.events_ = std::move(carried);
    fresh.eventsAppended_ = carriedCount;
    *this = std::move(fresh);

    const WorldBounds bounds = sizing_.bounds;
    Event bang;
    bang.kind = EventKind::BigBang;
    bang.tick = tick_;
    bang.objectId = cycle_.cycleIndex();
    bang.x = 0.5 * (bounds.minX + bounds.maxX);
    bang.y = 0.5 * (bounds.minY + bounds.maxY);
    bang.mass = initialDust_;
    bang.radius = std::sqrt(bounds.width() * bounds.width() + bounds.height() * bounds.height());
    events_.push_back(bang);
}

double World::dustRemaining() const
{
    double total = 0.0;
    for (const Nebula &nebula : nebulae_) {
        total += nebula.dust;
    }
    return total;
}

std::size_t World::remnantCount() const
{
    std::size_t count = 0;
    for (const Galaxy &galaxy : galaxies_) {
        count += galaxy.remnants.size();
    }
    return count;
}

std::uint64_t World::starCount() const
{
    std::uint64_t count = 0;
    for (const Galaxy &galaxy : galaxies_) {
        count += galaxy.stars.size();
    }
    return count;
}

std::size_t World::centralMassCount() const
{
    return galaxies_.size();
}

std::uint64_t World::stateDigest() const
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    hash = fnvMixU64(hash, seed_);
    hash = fnvMixU64(hash, tick_);
    hash = fnvMixDouble(hash, elapsed_);
    hash = fnvMixU64(hash, nextObjectId_);
    hash = fnvMixU64(hash, starsFormed_);
    hash = fnvMixU64(hash, supernovaCount_);
    hash = fnvMixU64(hash, blackHolesFormed_);
    hash = fnvMixU64(hash, starsConsumed_);
    hash = fnvMixU64(hash, galaxiesConsumed_);
    hash = fnvMixU64(hash, galaxyMerges_);
    hash = fnvMixU64(hash, galaxiesFormedDuringRun_);
    hash = fnvMixU64(hash, starMergers_);
    hash = fnvMixDouble(hash, initialDust_);

    for (const Galaxy &galaxy : galaxies_) {
        hash = fnvMixU64(hash, galaxy.id);
        hash = fnvMixDouble(hash, galaxy.center.x);
        hash = fnvMixDouble(hash, galaxy.center.y);
        hash = fnvMixDouble(hash, galaxy.velocity.x);
        hash = fnvMixDouble(hash, galaxy.velocity.y);
        hash = fnvMixDouble(hash, galaxy.radius);
        hash = fnvMixU64(hash, galaxy.lastEncounterTick);
        hash = fnvMixString(hash, galaxy.name);
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(galaxy.morphology));
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(galaxy.color));
        hash = fnvMixU64(hash, galaxy.anchor ? 1u : 0u);
        hash = fnvMixU64(hash, galaxy.centralCollapsed ? 1u : 0u);

        hash = fnvMixU64(hash, galaxy.central.id);
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(galaxy.central.type));
        hash = fnvMixDouble(hash, galaxy.central.mass);
        hash = fnvMixDouble(hash, galaxy.central.position.x);
        hash = fnvMixDouble(hash, galaxy.central.position.y);

        for (const Star &star : galaxy.stars) {
            hash = fnvMixU64(hash, star.id);
            hash = fnvMixDouble(hash, star.mass);
            hash = fnvMixDouble(hash, star.age);
            hash = fnvMixDouble(hash, star.position.x);
            hash = fnvMixDouble(hash, star.position.y);
            hash = fnvMixDouble(hash, star.velocity.x);
            hash = fnvMixDouble(hash, star.velocity.y);
            hash = fnvMixU64(hash, star.supernovaEmitted ? 1u : 0u);
            hash = fnvMixDouble(hash, star.lifeExpectancy);
            hash = fnvMixU64(hash, star.flung ? 1u : 0u);
            hash = fnvMixU64(hash, star.bornInStarburst ? 1u : 0u);
        }

        for (const SupernovaRemnant &remnant : galaxy.remnants) {
            hash = fnvMixU64(hash, remnant.id);
            hash = fnvMixDouble(hash, remnant.position.x);
            hash = fnvMixDouble(hash, remnant.position.y);
            hash = fnvMixDouble(hash, remnant.radius);
            hash = fnvMixDouble(hash, remnant.age);
            hash = fnvMixDouble(hash, remnant.lifetime);
        }
    }

    for (const Nebula &nebula : nebulae_) {
        hash = fnvMixU64(hash, nebula.id);
        hash = fnvMixDouble(hash, nebula.position.x);
        hash = fnvMixDouble(hash, nebula.position.y);
        hash = fnvMixDouble(hash, nebula.radius);
        hash = fnvMixDouble(hash, nebula.dust);
        hash = fnvMixDouble(hash, nebula.initialDust);
        hash = fnvMixU64(hash, nebula.depletedReported ? 1u : 0u);
        hash = fnvMixU64(hash, nebula.galaxySeeded ? 1u : 0u);
        hash = fnvMixDouble(hash, nebula.starburstEndsAt);
        hash = fnvMixDouble(hash, nebula.nextStarburstBirthAt);
    }

    for (const BlackHole &hole : blackHoles_) {
        hash = fnvMixU64(hash, hole.id);
        hash = fnvMixDouble(hash, hole.mass);
        hash = fnvMixDouble(hash, hole.position.x);
        hash = fnvMixDouble(hash, hole.position.y);
        hash = fnvMixDouble(hash, hole.velocity.x);
        hash = fnvMixDouble(hash, hole.velocity.y);
        hash = fnvMixU64(hash, hole.hostGalaxyId);
        hash = fnvMixU64(hash, hole.originGalaxyId);
        hash = fnvMixDouble(hash, hole.age);
        hash = fnvMixDouble(hash, hole.secondsSinceMeal);
        hash = fnvMixU64(hash, hole.consumedStars);
        hash = fnvMixU64(hash, hole.consumedGalaxies);
    }

    for (const Encounter &encounter : activeEncounters_) {
        hash = fnvMixU64(hash, encounter.galaxies.first);
        hash = fnvMixU64(hash, encounter.galaxies.second);
        hash = fnvMixU64(hash, encounter.triggeredNebulae.size());
        for (const std::uint64_t id : encounter.triggeredNebulae) {
            hash = fnvMixU64(hash, id);
        }
    }

    return hash;
}

} // namespace galactic
