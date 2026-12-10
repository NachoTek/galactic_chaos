#include "core/world.h"

#include "core/galaxy_catalog.h"
#include "core/rng.h"

#include <algorithm>
#include <cmath>
#include <string>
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

World World::generate(const Topology &topology, std::uint64_t seed, const WorldConfig &config)
{
    World world;
    world.seed_ = seed;
    world.topology_ = topology;
    world.config_ = config;
    world.sizing_ = computeWorldSizing(topology, config.density);

    if (!topology.isValid() || world.sizing_.expectedStars == 0) {
        return world;
    }

    Rng rng(seed);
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

    const std::vector<GalaxyArchetype> &anchors = galaxyAnchors();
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
            const double radiusFraction = sampleRadiusFraction(galaxy.morphology, rng.nextDouble());
            const double r = std::max(galaxy.radius * radiusFraction, 0.01 * galaxy.radius);
            const double angle = sampleSwarmAngle(galaxy.morphology, radiusFraction, rng.nextDouble(), rng.nextDouble());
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

            galaxy.stars.push_back(star);
        }
    }

    return world;
}

void World::step()
{
    step(kFixedTimestepSeconds);
}

void World::step(double dtSeconds)
{
    if (dtSeconds <= 0.0 || galaxies_.empty()) {
        return;
    }

    ++tick_;
    elapsed_ += dtSeconds;

    for (Galaxy &galaxy : galaxies_) {
        const Vec2 center = galaxy.central.position;
        const double gm = kGravitationalConstant * galaxy.central.mass;
        // Finite-size core: softening removes the 1/r^2 singularity so a star
        // on a near-radial plunge cannot be flung out by one bad timestep.
        const double softening = std::max(0.02 * galaxy.radius, 1.0);
        const double softeningSquared = softening * softening;

        for (Star &star : galaxy.stars) {
            const Vec2 delta = star.position - center;
            const double r2 = delta.lengthSquared();
            if (r2 > 1e-18) {
                // Symplectic (semi-implicit) Euler keeps orbits stable enough
                // for a wallpaper without a full n-body integrator.
                const double denom = r2 + softeningSquared;
                const Vec2 accel = delta * (-gm / (denom * std::sqrt(denom)));
                star.velocity += accel * dtSeconds;
            }
            star.position += star.velocity * dtSeconds;
            star.age += dtSeconds;

            if (!star.supernovaEmitted && star.mass >= config_.massiveStarMassThreshold
                && star.age >= config_.massiveStarLifespan) {
                star.supernovaEmitted = true;
                events_.push_back(Event{EventKind::StarSupernova, tick_, star.id});
            }
        }
    }

    events_.push_back(Event{EventKind::TickAdvanced, tick_, 0});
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

    for (const Galaxy &galaxy : galaxies_) {
        hash = fnvMixU64(hash, galaxy.id);
        hash = fnvMixDouble(hash, galaxy.center.x);
        hash = fnvMixDouble(hash, galaxy.center.y);
        hash = fnvMixDouble(hash, galaxy.radius);
        hash = fnvMixString(hash, galaxy.name);
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(galaxy.morphology));
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(galaxy.color));
        hash = fnvMixU64(hash, galaxy.anchor ? 1u : 0u);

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
        }
    }
    return hash;
}

} // namespace galactic
