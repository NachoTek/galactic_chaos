#include "core/world.h"

#include "core/rng.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace galactic {

namespace {

constexpr double kPi = 3.14159265358979323846;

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

Vec2 unitFromAngle(double angle)
{
    return {std::cos(angle), std::sin(angle)};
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
    const double galaxyRadius = std::max(world.sizing_.galaxyRadius, 1.0);

    // Place galaxy centers on a seeded jittered grid over the World bounds,
    // inset by one galaxy radius so swarms stay inside the World.
    const auto cols = static_cast<std::uint64_t>(std::ceil(std::sqrt(static_cast<double>(galaxyCount))));
    const std::uint64_t rows = (galaxyCount + cols - 1) / cols;
    const double insetX = std::min(galaxyRadius, bounds.width() * 0.25);
    const double insetY = std::min(galaxyRadius, bounds.height() * 0.25);
    const double usableW = std::max(bounds.width() - 2.0 * insetX, 1.0);
    const double usableH = std::max(bounds.height() - 2.0 * insetY, 1.0);
    const double cellW = usableW / static_cast<double>(cols);
    const double cellH = usableH / static_cast<double>(rows);

    // Split the finite star budget across galaxies; every galaxy gets at least
    // one star because expectedGalaxies is clamped by the budget.
    const std::uint64_t baseStars = starBudget / galaxyCount;
    std::uint64_t remainder = starBudget % galaxyCount;

    world.galaxies_.reserve(static_cast<std::size_t>(galaxyCount));

    for (std::uint64_t g = 0; g < galaxyCount; ++g) {
        Galaxy galaxy;
        galaxy.id = world.nextObjectId_++;

        const std::uint64_t col = g % cols;
        const std::uint64_t row = g / cols;
        const double jitterX = rng.range(0.15, 0.85);
        const double jitterY = rng.range(0.15, 0.85);
        galaxy.center = {bounds.minX + insetX + (static_cast<double>(col) + jitterX) * cellW,
                         bounds.minY + insetY + (static_cast<double>(row) + jitterY) * cellH};
        galaxy.radius = galaxyRadius * rng.range(0.85, 1.15);

        galaxy.central.id = world.nextObjectId_++;
        galaxy.central.type = static_cast<CentralMassType>(rng.nextBounded(3));
        galaxy.central.mass = rng.range(config.minCentralMass, config.maxCentralMass);
        galaxy.central.position = galaxy.center;

        std::uint64_t starCount = baseStars;
        if (remainder > 0) {
            ++starCount;
            --remainder;
        }
        galaxy.stars.reserve(static_cast<std::size_t>(starCount));

        const double escape = std::sqrt(2.0 * kGravitationalConstant * galaxy.central.mass / galaxy.radius);

        for (std::uint64_t s = 0; s < starCount; ++s) {
            Star star;
            star.id = world.nextObjectId_++;

            // Area-uniform radius inside the swarm.
            const double u = rng.nextDouble();
            const double r = std::max(galaxy.radius * std::sqrt(u), 0.01 * galaxy.radius);
            const double angle = rng.range(0.0, 2.0 * kPi);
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

        world.galaxies_.push_back(std::move(galaxy));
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

        for (Star &star : galaxy.stars) {
            const Vec2 delta = star.position - center;
            const double r2 = delta.lengthSquared();
            const double r = std::sqrt(r2);
            if (r > 1e-9) {
                // Symplectic (semi-implicit) Euler keeps orbits stable enough
                // for a wallpaper without a full n-body integrator.
                const Vec2 accel = delta * (-gm / (r2 * r));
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
