#include "core/world.h"

#include "core/galaxy_catalog.h"
#include "core/horizon.h"
#include "core/rng.h"
#include "core/starprojection.h"
#include "core/stellar.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory_resource>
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
}

Vec2 unitFromAngle(double angle)
{
    return {std::cos(angle), std::sin(angle)};
}

std::uint64_t splitMix64(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

// Appearance and Nebula-count decisions use their own derived streams, never
// the physics Rng. Changing a visual parameter must not shift any physics draw.
std::uint64_t nebulaDerivedSeed(std::uint64_t cycleSeed, std::uint64_t nebulaId,
                                std::uint64_t salt)
{
    return splitMix64(splitMix64(cycleSeed ^ salt) + nebulaId * 0x9e3779b97f4a7c15ULL);
}

std::uint64_t uniformBounded(Rng &rng, std::uint64_t range)
{
    if (range <= 1) {
        return 0;
    }
    const std::uint64_t threshold = (std::uint64_t(0) - range) % range;
    std::uint64_t value = rng.nextU64();
    while (value < threshold) {
        value = rng.nextU64();
    }
    return value % range;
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

// Sample the portion of each mass band available within the configured
// range. Normalize over the surviving bands so narrow and fixed-mass
// configurations still seed bodies throughout their requested range.
double sampleStellarMass(double sample, const WorldConfig &config, double massiveWeight)
{
    struct MassBand { double upper; double weight; };
    const double collapseMass = std::max(config.massiveStarMassThreshold, kRedDwarfUpperMass);
    const double solarUpper = std::min(1.5, collapseMass);
    const MassBand bands[] = {
        {kHydrogenBurningMass, 0.12},
        {kRedDwarfUpperMass, 0.71},
        {solarUpper, 0.16},
        {collapseMass, 0.009},
        {config.maxStarMass, massiveWeight},
    };

    double lower = config.minStarMass;
    double weight = 0.0;
    for (const auto &band : bands) {
        const double upper = std::min(band.upper, config.maxStarMass);
        if (upper > lower) {
            weight += band.weight;
            lower = upper;
        }
    }
    sample *= weight;
    lower = config.minStarMass;
    for (const auto &band : bands) {
        const double upper = std::min(band.upper, config.maxStarMass);
        if (upper > lower) {
            if (sample < band.weight)
                return lower + (upper - lower) * (sample / band.weight);
            sample -= band.weight;
            lower = upper;
        }
    }
    return config.maxStarMass;
}

double seededStellarAge(const Star &star, double sample)
{
    const double lifetime = stellarEvolutionLifetime(star);
    if (star.lifeExpectancy > 0.0)
        return 0.90 * sample * lifetime;
    if (lifetime == 0.0)
        return 5000.0 * sample;

    // Some Sun-like progenitors have already completed their luminous path.
    // Reuse the age draw so remnant seeding preserves the rest of the scene.
    constexpr double luminousFraction = 0.975;
    if (sample >= luminousFraction)
        return lifetime + 1800.0 * (sample - luminousFraction) / (1.0 - luminousFraction);
    sample /= luminousFraction;

    // A small, continuous old tail seeds giants and pre-giant Stars without
    // putting an entire cohort at the same age or concentrating their deaths.
    constexpr double oldTail = 0.025;
    const double progress = sample < 1.0 - oldTail
        ? 0.80 * sample / (1.0 - oldTail)
        : 0.80 + 0.185 * (sample - (1.0 - oldTail)) / oldTail;
    return progress * lifetime;
}

// Squared minimum distance from the origin to the segment a -> b.
double segmentClosestDistanceSquared(const Vec2 &a, const Vec2 &b)
{
    const Vec2 delta = b - a;
    const double lengthSquared = delta.lengthSquared();
    if (!(lengthSquared > 0.0)) {
        return a.lengthSquared();
    }
    const double t = std::clamp(-a.dot(delta) / lengthSquared, 0.0, 1.0);
    return (a + delta * t).lengthSquared();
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

// Area shared by two circles of radii r1 and r2 with centre distance d.
double circleOverlapArea(double r1, double r2, double d)
{
    if (!(r1 > 0.0) || !(r2 > 0.0) || !std::isfinite(d)) {
        return 0.0;
    }
    if (d >= r1 + r2) {
        return 0.0;
    }
    if (d <= std::fabs(r1 - r2)) {
        const double small = std::min(r1, r2);
        return kPi * small * small;
    }
    const double d2 = d * d;
    const double r1Sq = r1 * r1;
    const double r2Sq = r2 * r2;
    const double alpha = std::acos(std::clamp((d2 + r1Sq - r2Sq) / (2.0 * d * r1), -1.0, 1.0));
    const double beta = std::acos(std::clamp((d2 + r2Sq - r1Sq) / (2.0 * d * r2), -1.0, 1.0));
    const double lens = std::max(0.0, (-d + r1 + r2) * (d + r1 - r2) * (d - r1 + r2)
        * (d + r1 + r2));
    return r1Sq * alpha + r2Sq * beta - 0.5 * std::sqrt(lens);
}

// Grow toward blackHoleMaxMass without ever shrinking a hole that is already
// above the cap (coalescence can legitimately exceed the feeding ceiling).
double cappedMassGain(double currentMass, double gain, double maxMass)
{
    if (!(gain > 0.0) || !std::isfinite(gain)) {
        return currentMass;
    }
    const double room = maxMass - currentMass;
    if (!(room > 0.0)) {
        return currentMass;
    }
    return currentMass + std::min(gain, room);
}

// Deterministic slot mixer for the stellar-merger spatial buckets. Keeping
// this cheap matters on dense Survey swarms: it runs once per inserted Star
// and once per neighbour cell lookup every tick.
std::uint64_t mixedCellSlot(long long cx, long long cy)
{
    const std::uint64_t key =
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(cx)))
         << 32)
        | static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(cy)));
    return key * 0x9e3779b97f4a7c15ULL;
}

// --- Nebula horizon-capture subregion grid (#79) -------------------------
constexpr int kDustCoverageGrid = 64;
constexpr int kDustCoverageSampleAxis = 2;
constexpr int kDustCoverageSamples = kDustCoverageSampleAxis * kDustCoverageSampleAxis;
constexpr std::size_t kDustCoverageWords =
    (static_cast<std::size_t>(kDustCoverageGrid) * kDustCoverageGrid + 63) / 64;

void initializeDustCoverage(Nebula &nebula)
{
    if (!nebula.dustCoverageBits.empty()) {
        return;
    }
    nebula.dustCoverageBits.assign(kDustCoverageWords, 0);
    const double radius = nebula.radius;
    if (!(radius > 0.0)) {
        nebula.dustCoverageSampleScale = 0.0;
        return;
    }
    const double cellSize = (2.0 * radius) / static_cast<double>(kDustCoverageGrid);
    const double radiusSquared = radius * radius;
    std::uint64_t insideSamples = 0;
    for (int iy = 0; iy < kDustCoverageGrid; ++iy) {
        for (int ix = 0; ix < kDustCoverageGrid; ++ix) {
            for (int sy = 0; sy < kDustCoverageSampleAxis; ++sy) {
                for (int sx = 0; sx < kDustCoverageSampleAxis; ++sx) {
                    const double u = -radius
                        + (static_cast<double>(ix)
                           + (static_cast<double>(sx) + 0.5)
                               / static_cast<double>(kDustCoverageSampleAxis))
                            * cellSize;
                    const double v = -radius
                        + (static_cast<double>(iy)
                           + (static_cast<double>(sy) + 0.5)
                               / static_cast<double>(kDustCoverageSampleAxis))
                            * cellSize;
                    if (u * u + v * v <= radiusSquared) {
                        ++insideSamples;
                    }
                }
            }
        }
    }
    const double sampleArea =
        cellSize * cellSize / static_cast<double>(kDustCoverageSamples);
    const double sampledArea = sampleArea * static_cast<double>(insideSamples);
    nebula.dustCoverageSampleScale = sampledArea > 0.0
        ? (kPi * radiusSquared) / sampledArea
        : 0.0;
}

double dustCellWeight(const Nebula &nebula, int ix, int iy)
{
    const double radius = nebula.radius;
    if (!(radius > 0.0) || !(nebula.dustCoverageSampleScale > 0.0)) {
        return 0.0;
    }
    const double cellSize = (2.0 * radius) / static_cast<double>(kDustCoverageGrid);
    const double radiusSquared = radius * radius;
    int inside = 0;
    for (int sy = 0; sy < kDustCoverageSampleAxis; ++sy) {
        for (int sx = 0; sx < kDustCoverageSampleAxis; ++sx) {
            const double u = -radius
                + (static_cast<double>(ix)
                   + (static_cast<double>(sx) + 0.5)
                       / static_cast<double>(kDustCoverageSampleAxis))
                    * cellSize;
            const double v = -radius
                + (static_cast<double>(iy)
                   + (static_cast<double>(sy) + 0.5)
                       / static_cast<double>(kDustCoverageSampleAxis))
                    * cellSize;
            if (u * u + v * v <= radiusSquared) {
                ++inside;
            }
        }
    }
    if (inside == 0) {
        return 0.0;
    }
    const double sampleArea =
        cellSize * cellSize / static_cast<double>(kDustCoverageSamples);
    return static_cast<double>(inside) * sampleArea * nebula.dustCoverageSampleScale;
}

double pointRectDistanceSquared(const Vec2 &p, double x0, double x1, double y0, double y1)
{
    const double dx = p.x < x0 ? x0 - p.x : (p.x > x1 ? p.x - x1 : 0.0);
    const double dy = p.y < y0 ? y0 - p.y : (p.y > y1 ? p.y - y1 : 0.0);
    return dx * dx + dy * dy;
}

double pointSegmentDistanceSquared(const Vec2 &p, const Vec2 &a, const Vec2 &b)
{
    const Vec2 delta = b - a;
    const double lengthSquared = delta.lengthSquared();
    if (!(lengthSquared > 0.0)) {
        return (p - a).lengthSquared();
    }
    const double t = std::clamp((p - a).dot(delta) / lengthSquared, 0.0, 1.0);
    return (p - (a + delta * t)).lengthSquared();
}

bool segmentIntersectsRect(const Vec2 &a, const Vec2 &b,
                           double x0, double x1, double y0, double y1)
{
    double t0 = 0.0;
    double t1 = 1.0;
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const auto clip = [&](double p, double q) {
        if (p == 0.0) {
            return q >= 0.0;
        }
        const double r = q / p;
        if (p < 0.0) {
            if (r > t1) {
                return false;
            }
            if (r > t0) {
                t0 = r;
            }
        } else {
            if (r < t0) {
                return false;
            }
            if (r < t1) {
                t1 = r;
            }
        }
        return true;
    };
    return clip(-dx, a.x - x0) && clip(dx, x1 - a.x)
        && clip(-dy, a.y - y0) && clip(dy, y1 - a.y) && t0 <= t1;
}

double segmentRectDistanceSquared(const Vec2 &a, const Vec2 &b,
                                  double x0, double x1, double y0, double y1)
{
    if (segmentIntersectsRect(a, b, x0, x1, y0, y1)) {
        return 0.0;
    }
    double best = std::min(pointRectDistanceSquared(a, x0, x1, y0, y1),
                           pointRectDistanceSquared(b, x0, x1, y0, y1));
    const Vec2 corners[4] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    for (const Vec2 &corner : corners) {
        best = std::min(best, pointSegmentDistanceSquared(corner, a, b));
    }
    return best;
}

// Mark every as-yet-uncovered grid cell whose rectangle is touched by the
// swept horizon circle (segment a->b plus radius). Coordinates are relative
// to the nebula centre. When `accrued` is non-null, add each newly marked
// cell's clipped disk weight to it.
bool markDustCoverage(Nebula &nebula, const Vec2 &a, const Vec2 &b, double radius,
                      double *accrued)
{
    const double cloudRadius = nebula.radius;
    if (!(cloudRadius > 0.0) || !(radius > 0.0)) {
        return false;
    }
    initializeDustCoverage(nebula);
    if (!(nebula.dustCoverageSampleScale > 0.0)) {
        return false;
    }
    const double cellSize = (2.0 * cloudRadius) / static_cast<double>(kDustCoverageGrid);
    const double minX = std::min(a.x, b.x) - radius;
    const double maxX = std::max(a.x, b.x) + radius;
    const double minY = std::min(a.y, b.y) - radius;
    const double maxY = std::max(a.y, b.y) + radius;
    if (maxX < -cloudRadius || minX > cloudRadius || maxY < -cloudRadius
        || minY > cloudRadius) {
        return false;
    }
    const auto cellIndex = [&](double value) {
        return std::clamp(
            static_cast<int>(std::floor((value + cloudRadius) / cellSize)),
            0, kDustCoverageGrid - 1);
    };
    const int ix0 = cellIndex(minX);
    const int ix1 = cellIndex(maxX);
    const int iy0 = cellIndex(minY);
    const int iy1 = cellIndex(maxY);
    const double radiusSquared = radius * radius;
    const double tolerance = 1e-12 * std::max(radiusSquared, cellSize * cellSize);
    bool markedAny = false;
    for (int iy = iy0; iy <= iy1; ++iy) {
        const double y0 = -cloudRadius + static_cast<double>(iy) * cellSize;
        const double y1 = y0 + cellSize;
        for (int ix = ix0; ix <= ix1; ++ix) {
            const std::size_t index =
                static_cast<std::size_t>(iy) * kDustCoverageGrid + static_cast<std::size_t>(ix);
            const std::size_t wordIndex = index / 64;
            const std::uint64_t bit = 1ULL << (index % 64);
            if ((nebula.dustCoverageBits[wordIndex] & bit) != 0) {
                continue;
            }
            const double weight = dustCellWeight(nebula, ix, iy);
            if (!(weight > 0.0)) {
                continue;
            }
            const double x0 = -cloudRadius + static_cast<double>(ix) * cellSize;
            const double x1 = x0 + cellSize;
            if (segmentRectDistanceSquared(a, b, x0, x1, y0, y1)
                <= radiusSquared + tolerance) {
                nebula.dustCoverageBits[wordIndex] |= bit;
                markedAny = true;
                if (accrued != nullptr) {
                    *accrued += weight;
                }
            }
        }
    }
    return markedAny;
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
    case CentralMassType::Consumed:
        return "consumed";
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

double blackHoleHorizonRadius(double mass, const WorldConfig &config)
{
    return std::max(mass, 0.0) * std::max(config.blackHoleHorizonScale, 0.0);
}

double starContactRadius(double mass, const WorldConfig &config)
{
    const double scaled = config.starContactRadiusScale * std::sqrt(std::max(mass, 0.0));
    return std::max(config.starContactRadiusMin + scaled, 0.0);
}

// Mass-based effective radius for tidal binding and deformation (#81/#82).
double tidalStarRadius(double mass)
{
    return 0.4 + std::sqrt(std::max(mass, 0.0)) * 0.18;
}

double tidalDenseCoreRadius(double mass)
{
    return 1.5 + std::log10(std::max(mass, 1.0)) * 0.6;
}

bool World::refreshGeometry(const WorldGeometry &geometry)
{
    if (!geometry.isValid()) {
        return false;
    }
    const WorldBounds &bounds = geometry.bounds;
    if (!std::isfinite(bounds.minX) || !std::isfinite(bounds.minY)
        || !std::isfinite(bounds.maxX) || !std::isfinite(bounds.maxY)
        || !std::isfinite(bounds.width()) || !std::isfinite(bounds.height())
        || !std::isfinite(bounds.area())) {
        return false;
    }
    // computeWorldSizing rounds area * density to long long before clamping;
    // reject a non-finite or unrepresentable budget so it cannot overflow.
    const double limit = std::ldexp(1.0, 63);
    const double stars = geometry.coveredArea * config_.density.starsPerLogicalPixelSquared;
    const double galaxies = geometry.coveredArea * config_.density.galaxiesPerLogicalPixelSquared;
    if (!(stars >= 0.0) || !(galaxies >= 0.0) || !std::isfinite(stars)
        || !std::isfinite(galaxies) || stars >= limit || galaxies >= limit) {
        return false;
    }
    geometry_ = geometry;
    sizing_ = computeWorldSizing(geometry_, config_.density);
    return true;
}

World World::generate(const WorldGeometry &geometry, std::uint64_t seed, const WorldConfig &config)
{
    World world;
    world.seed_ = seed;
    world.geometry_ = geometry;
    world.config_ = config;
    world.cycle_ = Cycle(config.cycle);
    world.sizing_ = computeWorldSizing(geometry, config.density);
    world.rng_ = Rng(seed);

    if (world.sizing_.expectedStars == 0) {
        return world;
    }

    Rng &rng = world.rng_;
    const WorldBounds bounds = world.sizing_.bounds;
    const std::uint64_t galaxyCount = world.sizing_.expectedGalaxies;
    const std::uint64_t starBudget = world.sizing_.expectedStars;
    // Rare in dense worlds, with a higher fraction in sparse worlds so a
    // small population can still contain a few progenitors.
    const double massiveWeight = std::clamp(3.0 / double(starBudget), 0.0007, 0.025);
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

            star.mass = sampleStellarMass(rng.nextDouble(), config, massiveWeight);
            star.lifeExpectancy = computeStarLifespan(star.mass, config);
            const double ageSample = rng.nextDouble();
            star.age = seededStellarAge(star, ageSample);
            // Some already-evolved progenitors begin with only a short time
            // left. A continuous age distribution still allows quiet gaps and
            // clusters without affecting births or consuming another draw.
            if (config.visualPrototype && star.lifeExpectancy > 0.0) {
                constexpr double evolvedTail = 0.20;
                constexpr double ageKnee = 1.0 - evolvedTail;
                const double earliestDeath = 0.015 * star.lifeExpectancy;
                const double tailDuration = 0.20 * star.lifeExpectancy;
                const double timeLeft = ageSample < ageKnee
                    ? star.lifeExpectancy - (star.lifeExpectancy - tailDuration) * ageSample / ageKnee
                    : earliestDeath + (tailDuration - earliestDeath) * (1.0 - ageSample) / evolvedTail;
                star.age = star.lifeExpectancy - timeLeft;
            }
            // Seed compact remnants in mixed Survey populations. Reuse the
            // age draw and preserve the sampled mass and orbit.
            if (config.visualPrototype && config.maxStarMass > config.massiveStarMassThreshold
                && star.lifeExpectancy == 0.0 && star.mass >= 1.15 && star.mass <= 1.5
                && ageSample < 0.01) {
                star.neutronStar = true;
                star.age = 5000.0 * ageSample;
            }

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

    // A dust-bearing World draws one, two or three Nebulae with equal
    // probability from the Cycle seed. Explicit fixtures (min == max, or a
    // narrower explicit range) preserve the requested count. The draw uses a
    // derived stream, leaving the physics RNG untouched.
    const std::uint64_t minCount = std::min(config_.dust.minNebulae, config_.dust.maxNebulae);
    const std::uint64_t maxCount = std::max(config_.dust.minNebulae, config_.dust.maxNebulae);
    const std::uint64_t span = maxCount - minCount + 1;
    Rng countRng(nebulaDerivedSeed(seed_, 0, 0x6e6562756c61ULL));
    const std::uint64_t count = minCount + uniformBounded(countRng, span);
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

        // Appearance is deterministic from the Cycle seed and Nebula identity
        // (its id), independent of the physics stream. Every type is eligible
        // on every draw, so types may repeat within one Cycle.
        const std::uint64_t appearanceSeed =
            nebulaDerivedSeed(seed_, nebula.id, 0x617070656172ULL);
        nebula.appearanceSeed = appearanceSeed;
        Rng appearanceRng(appearanceSeed);
        nebula.appearanceType = static_cast<NebulaType>(
            uniformBounded(appearanceRng, 3));
        if (i == 0) {
            nebula.entranceDelay = 0.0;
        } else {
            const std::uint64_t delayBits = splitMix64(appearanceSeed ^ 0x64656c6179ULL);
            const double u = static_cast<double>(delayBits >> 11)
                * (1.0 / 9007199254740992.0);
            // Distinct strata keep the seeded start times strictly ordered
            // and inside the <= 0.35 s opening window.
            const double strata = (static_cast<double>(i) - 1.0 + 0.12 + 0.76 * u)
                / static_cast<double>(count - 1);
            nebula.entranceDelay = std::clamp(strata, 0.0, 1.0)
                * kNebulaMaxEntranceDelaySeconds;
        }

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
    appendEvent(formed);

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

// Flag stars an encounter has unbound, emitting exactly one event per star
// when the World's recording policy retains routine Star events.
void markFlungStars(Galaxy &galaxy, std::uint64_t tick, std::vector<Event> &events,
                    double stars, bool inertial, bool recordRoutineStarEvents)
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
        if (recordRoutineStarEvents) {
            events.push_back(Event{EventKind::StarFlung, tick, star.id, star.position.x,
                                   star.position.y, star.mass, 0.0});
        }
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
                  double hostStars, double visitorStars, bool inertial,
                  bool recordRoutineStarEvents)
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
        if (recordRoutineStarEvents) {
            events.push_back(Event{EventKind::StarCaptured, tick, captured.id,
                                   captured.position.x, captured.position.y, captured.mass,
                                   0.0});
        }
        return true;
    });
    host.stars.erase(remaining, host.stars.end());
}

Vec2 starWorldVelocity(const Galaxy &galaxy, const Star &star, bool physical)
{
    return physical ? star.velocity : star.velocity + galaxy.velocity;
}

// Specific orbital energy of a body at a World position and velocity relative
// to a Galaxy. Negative means gravitationally bound.
double galaxyBindingEnergy(const Galaxy &galaxy, const Vec2 &position, const Vec2 &worldVelocity)
{
    const double distance = std::max((position - galaxy.central.position).length(), 1e-9);
    const double softening = std::max(1.0, galaxy.radius * 0.02);
    const double binding = kGravitationalConstant * galaxy.central.mass
            / std::hypot(distance, softening)
        + kGravitationalConstant * stellarMass(galaxy)
            / std::hypot(distance, galaxy.radius * 0.42);
    const Vec2 relativeVelocity = worldVelocity - galaxy.velocity;
    return 0.5 * relativeVelocity.lengthSquared() - binding;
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
    // Galaxies whose central-black-hole horizon contact is deferred to the
    // chronological temporal resolver. Their swarm exchange waits until the
    // resolver has committed the structural merge.
    std::vector<char> pendingCentralMerge(count, 0);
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
                // #80: two central black holes coalesce only when their
                // horizons touch, including a fast crossing between step
                // endpoints. A Galaxy merge-radius overlap with a horizon gap
                // must leave both black holes and galaxies separate. Even on
                // contact, Galaxy dynamics only moves the independent
                // Galaxies; the chronological temporal resolver in
                // stepBlackHoles is the sole authority that commits a
                // central-black-hole Galaxy merge, removal, mass and event.
                bool centralCentralHorizonContact = false;
                if (a.central.type == CentralMassType::BlackHole
                    && b.central.type == CentralMassType::BlackHole) {
                    bool horizonContact = false;
                    const double horizonSum =
                        blackHoleHorizonRadius(a.central.mass, config_)
                        + blackHoleHorizonRadius(b.central.mass, config_);
                    if (horizonSum > 0.0) {
                        const auto cappedVelocity = [&](const Vec2 &velocity) {
                            const double speed = velocity.length();
                            if (!physical && speed > config_.galaxyMaxSpeed && speed > 0.0) {
                                return velocity * (config_.galaxyMaxSpeed / speed);
                            }
                            return velocity;
                        };
                        // Sweep the trajectory actually integrated this step:
                        // non-physical Galaxies are speed-capped before motion.
                        const Vec2 endA = a.center + cappedVelocity(a.velocity) * dtSeconds;
                        const Vec2 endB = b.center + cappedVelocity(b.velocity) * dtSeconds;
                        const Vec2 relativeStart = a.center - b.center;
                        const Vec2 relativeEnd = endA - endB;
                        const HorizonCrossing crossing =
                            horizonCrossing(relativeStart, relativeEnd, horizonSum);
                        horizonContact = crossing.hit;
                        centralCentralHorizonContact = horizonContact;
                    }
                    coalesced = horizonContact;
                }
                markFlungStars(a, tick_, events_, stars[i], physical,
                               recordRoutineStarEvents_);
                markFlungStars(b, tick_, events_, stars[j], physical,
                               recordRoutineStarEvents_);

                if (centralCentralHorizonContact) {
                    // Both Galaxies keep their own integrated motion and Stars
                    // this step; the chronological temporal resolver merges
                    // them at the true contact instant.
                    pendingCentralMerge[i] = 1;
                    pendingCentralMerge[j] = 1;
                } else if (coalesced) {
                    // The physical path reaches this branch only after the
                    // cores spiral together. Keep every Star's world velocity
                    // and position while switching to the common barycentre.
                    const Vec2 centerA = a.center;
                    const Vec2 centerB = b.center;
                    const Vec2 previousVelocityA = a.velocity;
                    const Vec2 previousVelocityB = b.velocity;
                    mergeGalaxyPair(i, j, massA, massB, encounterRadius, centerA, centerB,
                                    previousVelocityA, previousVelocityB, physical);
                    stars[i] += stars[j];
                    removed[j] = 1;
                } else if (!pendingCentralMerge[i] && !pendingCentralMerge[j]) {
                    captureStars(a, b, tick_, events_, stars[i], stars[j], physical,
                                 recordRoutineStarEvents_);
                    captureStars(b, a, tick_, events_, stars[j], stars[i], physical,
                                 recordRoutineStarEvents_);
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
    finalizeCentralEndpoints();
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

void World::mergeGalaxyPair(std::size_t i, std::size_t j, double massA, double massB,
                            double encounterRadius, Vec2 centerA, Vec2 centerB,
                            Vec2 previousVelocityA, Vec2 previousVelocityB, bool physical)
{
    Galaxy &a = galaxies_[i];
    Galaxy &b = galaxies_[j];
    const double pairMass = massA + massB;
    const Vec2 delta = centerB - centerA;
    const Vec2 mid = centerA + delta * (massB / pairMass);
    const CentralMassType typeA = a.central.type;
    const CentralMassType typeB = b.central.type;
    const double combinedCentralMass = a.central.mass + b.central.mass;
    CentralMassType resultType = typeA;
    bool collapsedToCentralHole = false;
    if (typeA == CentralMassType::Consumed || typeB == CentralMassType::Consumed) {
        // A swarm whose core was consumed has no central mass of its own; a
        // merger keeps the other core or hole (#79).
        if (typeA == CentralMassType::Consumed && typeB == CentralMassType::Consumed) {
            resultType = CentralMassType::Consumed;
        } else {
            resultType = typeA == CentralMassType::Consumed ? typeB : typeA;
        }
    } else if (typeA == CentralMassType::BlackHole || typeB == CentralMassType::BlackHole) {
        resultType = CentralMassType::BlackHole;
    } else if (typeA == CentralMassType::DenseCore && typeB == CentralMassType::DenseCore) {
        if (config_.enableBlackHoles
            && combinedCentralMass >= config_.denseCoreCollapseMassThreshold) {
            resultType = CentralMassType::BlackHole;
            collapsedToCentralHole = true;
        } else {
            resultType = CentralMassType::DenseCore;
        }
    }
    a.velocity = (a.velocity * massA + b.velocity * massB) / pairMass;
    a.central.type = resultType;
    a.central.mass = resultType == CentralMassType::Consumed
        ? 0.0
        : (typeA == CentralMassType::Consumed ? b.central.mass
            : (typeB == CentralMassType::Consumed ? a.central.mass : combinedCentralMass));
    a.center = mid;
    a.central.position = mid;

    if (!physical) {
        for (Star &star : a.stars)
            star.velocity += previousVelocityA - a.velocity;
        // Diffuse remnants keep their own World orbits across the merge.
        for (SupernovaRemnant &remnant : a.remnants)
            remnant.velocity += previousVelocityA - a.velocity;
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
    tidalStates_.erase(a.central.id);
    tidalStates_.erase(b.central.id);
    b.stars.clear();
    for (const SupernovaRemnant &remnant : b.remnants) {
        SupernovaRemnant moved = remnant;
        if (!physical)
            moved.velocity += previousVelocityB - a.velocity;
        a.remnants.push_back(moved);
    }
    b.remnants.clear();
    b.central.mass = 0.0;
    for (CentralBody &body : centralBodies_) {
        if (body.galaxyId == b.id) {
            body.galaxyId = a.id;
        }
    }
    ++galaxyMerges_;
    events_.push_back(
        Event{EventKind::GalaxyMerged, tick_, a.id, mid.x, mid.y, pairMass, encounterRadius});
    if (collapsedToCentralHole) {
        BlackHole proxy;
        proxy.mass = combinedCentralMass;
        ++blackHolesFormed_;
        events_.push_back(Event{EventKind::BlackHoleFormed, tick_, a.central.id, mid.x,
                                mid.y, combinedCentralMass,
                                blackHoleHorizonRadius(proxy, config_)});
    }
}

BlackHole *World::spawnBlackHoleAtMass(double mass, const Vec2 &position, const Galaxy &galaxy,
                                       const Vec2 *velocity)
{
    if (!config_.enableBlackHoles || blackHoles_.size() >= config_.maxBlackHoles) {
        return nullptr;
    }
    BlackHole hole;
    hole.id = nextObjectId_++;
    hole.mass = std::clamp(mass, config_.blackHoleMinMass, config_.blackHoleMaxMass);
    hole.position = position;
    hole.velocity = velocity != nullptr
        ? *velocity
        : galaxy.velocity
            + unitFromAngle(rng_.range(0.0, kTwoPi)) * config_.blackHoleInitialDriftSpeed;
    hole.hostGalaxyId = galaxy.id;
    hole.originGalaxyId = galaxy.id;
    blackHoles_.push_back(hole);
    ++blackHolesFormed_;
    events_.push_back(Event{EventKind::BlackHoleFormed, tick_, hole.id, hole.position.x, hole.position.y,
                            hole.mass, blackHoleHorizonRadius(hole.mass, config_)});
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
    blackHole.mass = cappedMassGain(blackHole.mass, gain, config_.blackHoleMaxMass);
    blackHole.secondsSinceMeal = 0.0;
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

void World::beginCentralTracks(
    const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters)
{
    centralBodies_.clear();
    for (const Galaxy &galaxy : galaxies_) {
        if (galaxy.central.type != CentralMassType::BlackHole) {
            continue;
        }
        CentralBody body;
        body.centralId = galaxy.central.id;
        body.galaxyId = galaxy.id;
        body.sourceGalaxyId = galaxy.id;
        body.mass = galaxy.central.mass;
        body.startPos = galaxy.central.position;
        for (const auto &entry : previousCenters) {
            if (entry.first == galaxy.id) {
                body.startPos = entry.second;
                break;
            }
        }
        body.endPos = galaxy.central.position;
        body.endKnown = false;
        centralBodies_.push_back(body);
    }
}

void World::finalizeCentralEndpoints()
{
    for (const Galaxy &galaxy : galaxies_) {
        if (galaxy.central.type != CentralMassType::BlackHole) {
            continue;
        }
        for (CentralBody &body : centralBodies_) {
            if (body.galaxyId == galaxy.id && !body.endKnown) {
                body.endPos = galaxy.central.position;
                body.endKnown = true;
            }
        }
    }
}

bool World::coalesceBlackHoles(double dtSeconds,
                               const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters,
                               std::vector<Vec2> &holePrevious,
                               std::vector<HorizonTrajectory> &trajectories,
                               bool staticBoundary)
{
    if (!staticBoundary) {
        trajectories.clear();
        finalizeCentralEndpoints();
    }

    std::vector<CentralBody> initialCentrals;
    if (!staticBoundary) {
        initialCentrals.reserve(centralBodies_.size() + galaxies_.size());
        for (const Galaxy &galaxy : galaxies_) {
            if (galaxy.central.type != CentralMassType::BlackHole) {
                continue;
            }
            std::vector<CentralBody> members;
            for (const CentralBody &body : centralBodies_) {
                if (body.galaxyId == galaxy.id) {
                    members.push_back(body);
                }
            }
            if (members.empty()) {
                CentralBody body;
                body.centralId = galaxy.central.id;
                body.galaxyId = galaxy.id;
                body.sourceGalaxyId = galaxy.id;
                body.mass = galaxy.central.mass;
                body.startPos = galaxy.central.position;
                for (const auto &entry : previousCenters) {
                    if (entry.first == galaxy.id) {
                        body.startPos = entry.second;
                        break;
                    }
                }
                body.endPos = galaxy.central.position;
                body.endKnown = true;
                initialCentrals.push_back(body);
                continue;
            }
            double memberMass = 0.0;
            for (const CentralBody &body : members) {
                memberMass += body.mass;
            }
            if (members.size() == 1) {
                members.front().centralId = galaxy.central.id;
            }
            const double residual = galaxy.central.mass - memberMass;
            if (residual > 1e-9) {
                CentralBody *target = &members.front();
                for (CentralBody &body : members) {
                    if (body.centralId == galaxy.central.id) {
                        target = &body;
                        break;
                    }
                }
                target->mass += residual;
            }
            for (CentralBody &body : members) {
                body.galaxyId = galaxy.id;
                body.endKnown = true;
                initialCentrals.push_back(body);
            }
        }
    }

    struct TemporalBody {
        bool central = false;
        std::uint64_t galaxyId = 0;
        std::vector<std::uint64_t> sourceGalaxyIds;
        BlackHole hole;
        double mass = 0.0;
        double startTime = 0.0;
        Vec2 startPos;
        Vec2 endPos;
        std::vector<HorizonSegment> history;
    };

    const auto galaxyIndex = [&](std::uint64_t id) -> std::size_t {
        for (std::size_t i = 0; i < galaxies_.size(); ++i) {
            if (galaxies_[i].id == id) {
                return i;
            }
        }
        return std::numeric_limits<std::size_t>::max();
    };
    const auto positionAt = [](const TemporalBody &body, double time) {
        const double span = 1.0 - body.startTime;
        if (!(span > 0.0)) {
            return body.endPos;
        }
        const double fraction = std::clamp((time - body.startTime) / span, 0.0, 1.0);
        return body.startPos + (body.endPos - body.startPos) * fraction;
    };
    const auto clipHistory = [&](const TemporalBody &body, double contactTime) {
        std::vector<HorizonSegment> clipped;
        clipped.reserve(body.history.size() + 1);
        for (const HorizonSegment &segment : body.history) {
            clipped.push_back(segment);
        }
        const double endTime = std::min(1.0, std::max(0.0, contactTime));
        if (endTime > body.startTime) {
            const double radius = blackHoleHorizonRadius(body.mass, config_);
            if (radius > 0.0) {
                clipped.push_back(HorizonSegment{body.hole.id, body.startPos,
                                                 positionAt(body, endTime),
                                                 body.startTime, endTime, radius, false});
            }
        }
        return clipped;
    };
    const auto hasSource = [](const TemporalBody &body, std::uint64_t id) {
        return std::find(body.sourceGalaxyIds.begin(), body.sourceGalaxyIds.end(), id)
            != body.sourceGalaxyIds.end();
    };

    std::vector<TemporalBody> entities;
    entities.reserve(blackHoles_.size()
                     + (staticBoundary ? galaxies_.size() : initialCentrals.size()));
    if (staticBoundary) {
        // End-of-tick boundary: treat every surviving hole as static at its
        // current position so no pre-contact path or history is replayed.
        for (std::size_t i = 0; i < blackHoles_.size(); ++i) {
            TemporalBody body;
            body.central = false;
            body.hole = blackHoles_[i];
            body.mass = blackHoles_[i].mass;
            body.startTime = 1.0;
            body.startPos = blackHoles_[i].position;
            body.endPos = blackHoles_[i].position;
            entities.push_back(std::move(body));
        }
        for (const Galaxy &galaxy : galaxies_) {
            if (galaxy.central.type != CentralMassType::BlackHole) {
                continue;
            }
            TemporalBody body;
            body.central = true;
            body.galaxyId = galaxy.id;
            body.sourceGalaxyIds.push_back(galaxy.id);
            body.hole.id = galaxy.central.id;
            body.hole.mass = galaxy.central.mass;
            body.hole.position = galaxy.central.position;
            body.hole.hostGalaxyId = galaxy.id;
            body.hole.originGalaxyId = galaxy.id;
            body.hole.velocity = galaxy.velocity;
            body.mass = galaxy.central.mass;
            body.startTime = 1.0;
            body.startPos = galaxy.central.position;
            body.endPos = galaxy.central.position;
            entities.push_back(std::move(body));
        }
    } else {
        for (std::size_t i = 0; i < blackHoles_.size(); ++i) {
            TemporalBody body;
            body.central = false;
            body.hole = blackHoles_[i];
            body.mass = blackHoles_[i].mass;
            body.startTime = 0.0;
            body.startPos = holePrevious[i];
            body.endPos = blackHoles_[i].position;
            entities.push_back(std::move(body));
        }
        for (const CentralBody &central : initialCentrals) {
            TemporalBody body;
            body.central = true;
            body.galaxyId = central.galaxyId;
            body.sourceGalaxyIds.push_back(central.sourceGalaxyId);
            body.hole.id = central.centralId;
            body.hole.mass = central.mass;
            body.hole.position = central.endPos;
            body.hole.hostGalaxyId = central.galaxyId;
            body.hole.originGalaxyId = central.sourceGalaxyId;
            const std::size_t gi = galaxyIndex(central.galaxyId);
            if (gi != std::numeric_limits<std::size_t>::max()) {
                body.hole.velocity = galaxies_[gi].velocity;
            }
            body.mass = central.mass;
            body.startTime = 0.0;
            body.startPos = central.startPos;
            body.endPos = central.endPos;
            entities.push_back(std::move(body));
        }
    }

    struct Candidate {
        bool found = false;
        double time = 0.0;
        std::uint64_t keepId = 0;
        std::uint64_t otherId = 0;
        std::size_t keeper = 0;
        std::size_t donor = 0;
    };

    // One chronological contact loop serves roaming-roaming, central-roaming
    // and central-central pairs. Each active entity carries its own linear
    // motion and mass (therefore horizon radius) over [startTime, 1]; a
    // contact clips both active segments into histories and starts the product
    // at the contact instant, so later candidates see the updated timeline.
    bool mergedAny = false;
    for (;;) {
        if (entities.size() < 2) {
            break;
        }
        Candidate best;
        for (std::size_t a = 0; a < entities.size(); ++a) {
            for (std::size_t b = a + 1; b < entities.size(); ++b) {
                const TemporalBody &left = entities[a];
                const TemporalBody &right = entities[b];
                const double start = std::max(left.startTime, right.startTime);
                if (start > 1.0) {
                    continue;
                }
                const double radius = blackHoleHorizonRadius(left.mass, config_)
                    + blackHoleHorizonRadius(right.mass, config_);
                if (!(radius > 0.0)) {
                    continue;
                }
                const Vec2 relativeStart =
                    positionAt(left, start) - positionAt(right, start);
                const Vec2 relativeEnd = left.endPos - right.endPos;
                const HorizonCrossing crossing =
                    horizonCrossing(relativeStart, relativeEnd, radius);
                if (!crossing.hit) {
                    continue;
                }
                const double time = start + crossing.t * (1.0 - start);

                std::size_t keeper = a;
                std::size_t donor = b;
                if (left.central && right.central) {
                    if (left.galaxyId == right.galaxyId) {
                        const std::size_t gi = galaxyIndex(left.galaxyId);
                        if (gi != std::numeric_limits<std::size_t>::max()) {
                            const std::uint64_t ownerCentralId =
                                galaxies_[gi].central.id;
                            const bool leftOwner = left.hole.id == ownerCentralId;
                            const bool rightOwner = right.hole.id == ownerCentralId;
                            if (!leftOwner && rightOwner) {
                                keeper = b;
                                donor = a;
                            } else if (!leftOwner && !rightOwner
                                       && right.hole.id < left.hole.id) {
                                keeper = b;
                                donor = a;
                            }
                        } else if (right.hole.id < left.hole.id) {
                            keeper = b;
                            donor = a;
                        }
                    } else {
                        const std::size_t leftGalaxy = galaxyIndex(left.galaxyId);
                        const std::size_t rightGalaxy = galaxyIndex(right.galaxyId);
                        if (leftGalaxy != std::numeric_limits<std::size_t>::max()
                            && rightGalaxy != std::numeric_limits<std::size_t>::max()) {
                            if (rightGalaxy < leftGalaxy) {
                                keeper = b;
                                donor = a;
                            }
                        } else if (right.hole.id < left.hole.id) {
                            keeper = b;
                            donor = a;
                        }
                    }
                } else if (!left.central && right.central) {
                    keeper = b;
                    donor = a;
                } else if (!left.central && !right.central
                           && right.hole.id < left.hole.id) {
                    keeper = b;
                    donor = a;
                }
                const std::uint64_t keepId = entities[keeper].hole.id;
                const std::uint64_t otherId = entities[donor].hole.id;
                if (!best.found || time < best.time
                    || (time == best.time
                        && (keepId < best.keepId
                            || (keepId == best.keepId && otherId < best.otherId)))) {
                    best.found = true;
                    best.time = time;
                    best.keepId = keepId;
                    best.otherId = otherId;
                    best.keeper = keeper;
                    best.donor = donor;
                }
            }
        }
        if (!best.found) {
            break;
        }

        TemporalBody left = entities[best.keeper];
        TemporalBody right = entities[best.donor];
        const double combinedMass = left.mass + right.mass;
        std::vector<HorizonSegment> history = clipHistory(left, best.time);
        std::vector<HorizonSegment> rightHistory = clipHistory(right, best.time);
        history.insert(history.end(), rightHistory.begin(), rightHistory.end());

        // Keep the keeper's identity and trajectory-owner fields, but carry
        // the donor's metadata and accumulated consumed statistics into the
        // product before any branch adjusts identity fields.
        BlackHole accumulatedHole = left.hole;
        accumulatedHole.age = std::max(left.hole.age, right.hole.age);
        accumulatedHole.secondsSinceMeal =
            std::min(left.hole.secondsSinceMeal, right.hole.secondsSinceMeal);
        accumulatedHole.consumedStars =
            left.hole.consumedStars + right.hole.consumedStars;
        accumulatedHole.consumedGalaxies =
            left.hole.consumedGalaxies + right.hole.consumedGalaxies;
        accumulatedHole.consumedCores =
            left.hole.consumedCores + right.hole.consumedCores;
        accumulatedHole.consumedDust =
            left.hole.consumedDust + right.hole.consumedDust;
        accumulatedHole.mass = combinedMass;

        TemporalBody merged;
        merged.mass = combinedMass;
        merged.startTime = best.time;
        merged.history = std::move(history);
        merged.hole = accumulatedHole;

        if (left.central || right.central) {
            merged.central = true;
            merged.galaxyId = left.galaxyId;
            merged.sourceGalaxyIds = left.sourceGalaxyIds;
            for (std::uint64_t source : right.sourceGalaxyIds) {
                if (!hasSource(merged, source)) {
                    merged.sourceGalaxyIds.push_back(source);
                }
            }

            if (left.central && right.central) {
                if (left.galaxyId != right.galaxyId) {
                    const std::size_t keepGalaxyIndex = galaxyIndex(left.galaxyId);
                    const std::size_t removeGalaxyIndex = galaxyIndex(right.galaxyId);
                    if (keepGalaxyIndex != std::numeric_limits<std::size_t>::max()
                        && removeGalaxyIndex != std::numeric_limits<std::size_t>::max()
                        && keepGalaxyIndex != removeGalaxyIndex) {
                        const auto ownerMass = [&](std::uint64_t galaxyId) {
                            double total = 0.0;
                            bool found = false;
                            for (const TemporalBody &entity : entities) {
                                if (entity.central && entity.galaxyId == galaxyId) {
                                    total += entity.mass;
                                    found = true;
                                }
                            }
                            if (!found) {
                                const std::size_t gi = galaxyIndex(galaxyId);
                                if (gi != std::numeric_limits<std::size_t>::max()) {
                                    total = galaxies_[gi].central.mass;
                                }
                            }
                            return total;
                        };
                        Galaxy &ga = galaxies_[keepGalaxyIndex];
                        Galaxy &gb = galaxies_[removeGalaxyIndex];
                        // A central-black-hole Galaxy keeps its own
                        // trajectory when it absorbs a roaming hole earlier in
                        // this tick, so the structural barycentre still uses
                        // the two Galaxy path masses while the committed
                        // central mass includes every absorbed hole.
                        const double trajectoryMassA = ga.central.mass;
                        const double trajectoryMassB = gb.central.mass;
                        ga.central.mass = ownerMass(ga.id);
                        gb.central.mass = ownerMass(gb.id);
                        const double massA = trajectoryMassA
                            + (config_.visualPrototype ? stellarMass(ga) : 0.0);
                        const double massB = trajectoryMassB
                            + (config_.visualPrototype ? stellarMass(gb) : 0.0);
                        const double encounterRadius = config_.galaxyEncounterRadiusFactor
                            * (ga.radius + gb.radius);
                        const Vec2 centerA = ga.center;
                        const Vec2 centerB = gb.center;
                        const Vec2 velocityA = ga.velocity;
                        const Vec2 velocityB = gb.velocity;
                        const std::uint64_t keepGalaxyId = ga.id;
                        const std::uint64_t removeGalaxyId = gb.id;
                        mergeGalaxyPair(keepGalaxyIndex, removeGalaxyIndex, massA, massB,
                                        encounterRadius, centerA, centerB, velocityA,
                                        velocityB, config_.visualPrototype);
                        std::vector<char> removed(galaxies_.size(), 0);
                        removed[removeGalaxyIndex] = 1;
                        compactRemovedGalaxies(removed);
                        for (TemporalBody &entity : entities) {
                            if (entity.galaxyId == removeGalaxyId) {
                                entity.galaxyId = keepGalaxyId;
                            }
                        }
                        merged.galaxyId = keepGalaxyId;
                    }
                }
                const std::size_t survivorIndex = galaxyIndex(merged.galaxyId);
                const Vec2 leftPosition = positionAt(left, best.time);
                const Vec2 rightPosition = positionAt(right, best.time);
                merged.startPos = (leftPosition * left.mass
                                   + rightPosition * right.mass) / combinedMass;
                if (survivorIndex != std::numeric_limits<std::size_t>::max()) {
                    merged.hole.id = galaxies_[survivorIndex].central.id;
                    merged.hole.velocity = galaxies_[survivorIndex].velocity;
                    merged.hole.hostGalaxyId = galaxies_[survivorIndex].id;
                    merged.endPos = galaxies_[survivorIndex].central.position;
                } else {
                    merged.endPos = left.endPos;
                }
                merged.hole.position = merged.endPos;
            } else {
                // A central hole anchors its Galaxy and absorbs the roaming
                // hole at its own contact position, keeping its own path.
                merged.startPos = positionAt(left, best.time);
                merged.endPos = left.endPos;
                merged.hole.position = merged.endPos;
            }
        } else {
            const Vec2 leftPosition = positionAt(left, best.time);
            const Vec2 rightPosition = positionAt(right, best.time);
            const Vec2 contactPosition = (leftPosition * left.mass
                                          + rightPosition * right.mass) / combinedMass;
            const Vec2 velocity = (left.hole.velocity * left.mass
                                   + right.hole.velocity * right.mass) / combinedMass;
            merged.central = false;
            merged.hole.mass = combinedMass;
            merged.hole.velocity = velocity;
            merged.startPos = contactPosition;
            merged.endPos =
                contactPosition + velocity * ((1.0 - best.time) * dtSeconds);
            merged.hole.position = merged.endPos;
        }
        merged.hole.mass = combinedMass;

        mergedAny = true;
        ++blackHoleMergers_;
        events_.push_back(Event{EventKind::BlackHoleMerged, tick_, merged.hole.id,
                                merged.endPos.x, merged.endPos.y, combinedMass,
                                blackHoleHorizonRadius(combinedMass, config_)});

        const std::size_t lo = std::min(best.keeper, best.donor);
        const std::size_t hi = std::max(best.keeper, best.donor);
        entities.erase(entities.begin() + static_cast<std::ptrdiff_t>(hi));
        entities[lo] = std::move(merged);
    }

    if (staticBoundary) {
        if (!mergedAny) {
            centralBodies_.clear();
            return false;
        }
        blackHoles_.clear();
        for (TemporalBody &entity : entities) {
            if (entity.central) {
                const std::size_t gi = galaxyIndex(entity.galaxyId);
                if (gi != std::numeric_limits<std::size_t>::max()) {
                    galaxies_[gi].central.mass = entity.mass;
                    galaxies_[gi].central.position = entity.endPos;
                }
                continue;
            }
            BlackHole hole = entity.hole;
            hole.mass = entity.mass;
            hole.position = entity.endPos;
            blackHoles_.push_back(hole);
        }
        if (mergedAny) {
            updateBlackHoleHosts();
        }
        centralBodies_.clear();
        return mergedAny;
    }

    blackHoles_.clear();
    holePrevious.clear();
    std::vector<std::size_t> entityHoleIndex(
        entities.size(), std::numeric_limits<std::size_t>::max());
    for (std::size_t i = 0; i < entities.size(); ++i) {
        TemporalBody &entity = entities[i];
        if (entity.central) {
            const std::size_t gi = galaxyIndex(entity.galaxyId);
            if (gi != std::numeric_limits<std::size_t>::max()) {
                galaxies_[gi].central.mass = entity.mass;
                galaxies_[gi].central.position = entity.endPos;
            }
            continue;
        }
        BlackHole hole = entity.hole;
        hole.mass = entity.mass;
        hole.position = entity.endPos;
        blackHoles_.push_back(hole);
        entityHoleIndex[i] = blackHoles_.size() - 1;
        holePrevious.push_back(entity.startPos);
    }

    for (std::size_t i = 0; i < entities.size(); ++i) {
        TemporalBody &entity = entities[i];
        const double activeRadius = blackHoleHorizonRadius(entity.mass, config_);
        if (entity.startTime <= 1.0 && activeRadius > 0.0) {
            entity.history.push_back(HorizonSegment{entity.hole.id, entity.startPos,
                                                    entity.endPos, entity.startTime,
                                                    1.0, activeRadius, true});
        }
    }
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const TemporalBody &entity = entities[i];
        const std::size_t galaxyIdx = entity.central ? galaxyIndex(entity.galaxyId)
                                                     : std::numeric_limits<std::size_t>::max();
        for (const HorizonSegment &segment : entity.history) {
            if (!(segment.radius > 0.0)) {
                continue;
            }
            HorizonTrajectory trajectory;
            trajectory.horizonId = segment.horizonId;
            trajectory.start = segment.start;
            trajectory.end = segment.end;
            trajectory.startTime = segment.startTime;
            trajectory.endTime = segment.endTime;
            trajectory.radius = segment.radius;
            trajectory.active = segment.active;
            if (entity.central) {
                if (galaxyIdx == std::numeric_limits<std::size_t>::max()) {
                    continue;
                }
                trajectory.galaxy = &galaxies_[galaxyIdx];
            } else {
                if (entityHoleIndex[i] == std::numeric_limits<std::size_t>::max()) {
                    continue;
                }
                trajectory.hole = &blackHoles_[entityHoleIndex[i]];
            }
            const double margin = segment.radius + 1e-9;
            trajectory.minX = std::min(segment.start.x, segment.end.x) - margin;
            trajectory.maxX = std::max(segment.start.x, segment.end.x) + margin;
            trajectory.minY = std::min(segment.start.y, segment.end.y) - margin;
            trajectory.maxY = std::max(segment.start.y, segment.end.y) + margin;
            trajectories.push_back(trajectory);
        }
    }
    centralBodies_.clear();
    return mergedAny;
}

World::HorizonHit World::earliestHorizonHit(
    const Vec2 &previous, const Vec2 &current,
    const std::vector<HorizonTrajectory> &trajectories) const
{
    HorizonHit best;
    const Vec2 motion = current - previous;
    // Conservative swept bounding box of the moving body. The 1e-9 World-unit
    // margin keeps exact tangencies inside the exact path below.
    const double bodyMinX = std::min(previous.x, current.x) - 1e-9;
    const double bodyMaxX = std::max(previous.x, current.x) + 1e-9;
    const double bodyMinY = std::min(previous.y, current.y) - 1e-9;
    const double bodyMaxY = std::max(previous.y, current.y) + 1e-9;
    for (const HorizonTrajectory &segment : trajectories) {
        if (!(segment.radius > 0.0)) {
            continue;
        }
        if (segment.maxX < bodyMinX || segment.minX > bodyMaxX
            || segment.maxY < bodyMinY || segment.minY > bodyMaxY) {
            continue;
        }
        const double startTime = std::clamp(segment.startTime, 0.0, 1.0);
        const double endTime = std::clamp(segment.endTime, 0.0, 1.0);
        if (endTime < startTime) {
            continue;
        }
        const Vec2 bodyStart = previous + motion * startTime;
        const Vec2 bodyEnd = previous + motion * endTime;
        const HorizonCrossing crossing = horizonCrossing(
            bodyStart - segment.start, bodyEnd - segment.end, segment.radius);
        if (!crossing.hit) {
            continue;
        }
        const double time = startTime + crossing.t * (endTime - startTime);
        const Vec2 point = bodyStart + (bodyEnd - bodyStart) * crossing.t;
        const bool better = !best.hit || time < best.time
            || (time == best.time && startTime > best.segmentStart)
            || (time == best.time && startTime == best.segmentStart
                && segment.horizonId < best.horizonId);
        if (better) {
            best.hit = true;
            best.time = time;
            best.point = point;
            best.radius = segment.radius;
            best.horizonId = segment.horizonId;
            best.segmentStart = startTime;
            best.hole = segment.hole;
            best.galaxy = segment.galaxy;
        }
    }
    return best;
}
void World::stepBlackHoles(double dtSeconds,
                           const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters)
{
    bool hasCentralBlackHole = false;
    for (const Galaxy &galaxy : galaxies_) {
        if (galaxy.central.type == CentralMassType::BlackHole) {
            hasCentralBlackHole = true;
            break;
        }
    }
    if (blackHoles_.empty() && !hasCentralBlackHole && debris_.empty()) {
        return;
    }

    // Positions at the start of this step's hole motion, for swept crossings.
    std::vector<Vec2> holePrevious;
    holePrevious.reserve(blackHoles_.size());
    for (const BlackHole &hole : blackHoles_) {
        holePrevious.push_back(hole.position);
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

    // --- Horizon contact: overlapping black holes coalesce -----------------
    std::vector<HorizonTrajectory> trajectories;
    coalesceBlackHoles(dtSeconds, previousCenters, holePrevious, trajectories);
    bool horizonMassGrew = false;
    const auto syncActiveTrajectories = [&]() {
        for (HorizonTrajectory &segment : trajectories) {
            if (!segment.active) {
                continue;
            }
            if (segment.hole != nullptr) {
                segment.radius = blackHoleHorizonRadius(segment.hole->mass, config_);
            } else if (segment.galaxy != nullptr) {
                segment.radius = blackHoleHorizonRadius(segment.galaxy->central.mass, config_);
            }
            const double margin = segment.radius + 1e-9;
            segment.minX = std::min(segment.start.x, segment.end.x) - margin;
            segment.maxX = std::max(segment.start.x, segment.end.x) + margin;
            segment.minY = std::min(segment.start.y, segment.end.y) - margin;
            segment.maxY = std::max(segment.start.y, segment.end.y) + margin;
        }
    };
    const auto feedRoamingMeal = [&](BlackHole &hole, double meal, double gainCap) {
        const double before = hole.mass;
        feedBlackHole(hole, meal, gainCap);
        if (hole.mass > before) {
            horizonMassGrew = true;
        }
    };
    const auto feedCentralMeal = [&](Galaxy &galaxy, double meal, double gainCap) {
        const double gain = std::min(meal * config_.blackHoleFeedGain, gainCap);
        const double before = galaxy.central.mass;
        galaxy.central.mass = cappedMassGain(galaxy.central.mass, gain,
                                             config_.blackHoleMaxMass);
        if (galaxy.central.mass > before) {
            horizonMassGrew = true;
        }
    };

    // --- Horizon capture: central and roaming holes share one edge ---------
    auto buildTargets = [&]() {
        std::vector<BlackHoleField> built;
        built.reserve(blackHoles_.size() + galaxies_.size());
        for (std::size_t i = 0; i < blackHoles_.size(); ++i) {
            BlackHole &hole = blackHoles_[i];
            const double radius = blackHoleHorizonRadius(hole.mass, config_);
            if (radius <= 0.0) {
                continue;
            }
            built.push_back(BlackHoleField{hole.id, holePrevious[i], hole.position,
                                           hole.velocity, hole.mass, radius, &hole, nullptr});
        }
        for (Galaxy &galaxy : galaxies_) {
            if (galaxy.central.type != CentralMassType::BlackHole) {
                continue;
            }
            const double radius = blackHoleHorizonRadius(galaxy.central.mass, config_);
            if (radius <= 0.0) {
                continue;
            }
            Vec2 previous = galaxy.central.position;
            for (const auto &entry : previousCenters) {
                if (entry.first == galaxy.id) {
                    previous = entry.second;
                    break;
                }
            }
            built.push_back(BlackHoleField{galaxy.central.id, previous, galaxy.central.position,
                                           galaxy.velocity, galaxy.central.mass, radius, nullptr,
                                           &galaxy});
        }
        return built;
    };

    std::vector<BlackHoleField> targets = buildTargets();

    // Dense cores cross the same horizon individually. A consumed core leaves
    // its Galaxy and exterior Stars intact; nothing swallows a whole Galaxy.
    for (Galaxy &galaxy : galaxies_) {
        if (galaxy.central.type != CentralMassType::DenseCore || galaxy.central.mass <= 0.0) {
            continue;
        }
        Vec2 previous = galaxy.central.position;
        for (const auto &entry : previousCenters) {
            if (entry.first == galaxy.id) {
                previous = entry.second;
                break;
            }
        }
        const HorizonHit hit = earliestHorizonHit(previous, galaxy.central.position,
                                                  trajectories);
        if (!hit.hit) {
            continue;
        }
        const double coreMass = galaxy.central.mass;
        const Vec2 capturePoint = hit.point;
        if (hit.hole != nullptr) {
            feedRoamingMeal(*hit.hole, coreMass, config_.blackHoleMaxGainPerGalaxy);
            ++hit.hole->consumedCores;
        } else if (hit.galaxy != nullptr) {
            feedCentralMeal(*hit.galaxy, coreMass, config_.blackHoleMaxGainPerGalaxy);
        }
        galaxy.central.type = CentralMassType::Consumed;
        galaxy.central.mass = 0.0;
        galaxy.central.position = capturePoint;
        tidalStates_.erase(galaxy.central.id);
        ++denseCoresConsumed_;
        events_.push_back(Event{EventKind::DenseCoreConsumed, tick_, galaxy.central.id,
                                capturePoint.x, capturePoint.y, coreMass, hit.radius});
    }

    syncActiveTrajectories();
    const bool physical = config_.visualPrototype;
    for (Galaxy &galaxy : galaxies_) {
        std::vector<char> eaten(galaxy.stars.size(), 0);
        bool anyEaten = false;
        for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
            Star &star = galaxy.stars[s];
            // Reconstruct the Star's previous World position from the exact
            // displacement stepSwarms applied.
            const Vec2 starPrevious = physical
                ? star.position - star.velocity * dtSeconds
                : star.position - (star.velocity + galaxy.velocity) * dtSeconds;
            const HorizonHit hit = earliestHorizonHit(starPrevious, star.position,
                                                      trajectories);
            if (!hit.hit) {
                continue;
            }
            eaten[s] = 1;
            anyEaten = true;
            const Vec2 capturePoint = hit.point;
            if (hit.hole != nullptr) {
                feedRoamingMeal(*hit.hole, star.mass, config_.blackHoleMaxGainPerMeal);
                ++hit.hole->consumedStars;
            } else if (hit.galaxy != nullptr) {
                feedCentralMeal(*hit.galaxy, star.mass, config_.blackHoleMaxGainPerMeal);
            }
            ++starsConsumed_;
            appendEvent(Event{EventKind::StarConsumed, tick_, star.id, capturePoint.x,
                              capturePoint.y, star.mass, hit.radius});
            tidalStates_.erase(star.id);
        }
        if (anyEaten) {
            std::vector<Star> survivors;
            survivors.reserve(galaxy.stars.size());
            for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
                if (!eaten[s]) {
                    survivors.push_back(galaxy.stars[s]);
                } else {
                    tidalStates_.erase(galaxy.stars[s].id);
                }
            }
            galaxy.stars.swap(survivors);
        }
    }

    // --- Nebula dust: only the part crossed by the horizon is captured -----
    for (Nebula &nebula : nebulae_) {
        if (!(nebula.radius > 0.0) || nebula.dust <= 0.0) {
            continue;
        }
        const double cloudArea = kPi * nebula.radius * nebula.radius;
        // Use the full swept histories: a central progenitor removed by a
        // merger still owns its pre-contact horizon path (credited to the
        // final survivor), while a post-contact ghost path never exists.
        for (const HorizonTrajectory &segment : trajectories) {
            if (!(segment.radius > 0.0) || segment.endTime < segment.startTime) {
                continue;
            }
            DustHorizonMemory *memory = nullptr;
            for (DustHorizonMemory &entry : nebula.horizonMemory) {
                if (entry.horizonId == segment.horizonId) {
                    memory = &entry;
                    break;
                }
            }
            const Vec2 segmentStart = segment.start;
            const Vec2 segmentEnd = segment.end;
            const double distance = (segmentEnd - nebula.position).length();
            const double overlap = circleOverlapArea(nebula.radius, segment.radius, distance);
            const double previousOverlap = memory != nullptr ? memory->overlapArea : 0.0;
            const Vec2 relativeStart = segmentStart - nebula.position;
            const Vec2 relativeEnd = segmentEnd - nebula.position;
            const bool stationary = (segmentEnd - segmentStart).lengthSquared() <= 1e-24;
            const double closestSquared = segmentClosestDistanceSquared(relativeStart, relativeEnd);
            const double reach = nebula.radius + segment.radius;
            const bool sweepMeetsCloud = closestSquared <= reach * reach
                + 1e-12 * std::max(reach * reach, 1.0);
            if (memory == nullptr && overlap <= 0.0 && !sweepMeetsCloud) {
                continue;
            }
            if (memory == nullptr) {
                DustHorizonMemory fresh;
                fresh.horizonId = segment.horizonId;
                nebula.horizonMemory.push_back(fresh);
                memory = &nebula.horizonMemory.back();
            }
            memory->center = segmentEnd;
            memory->radius = segment.radius;
            memory->overlapArea = overlap;

            double newArea = 0.0;
            if (stationary && nebula.dustCoverageBits.empty()) {
                // Preserve the exact analytic lens for the first stationary
                // overlap (the common seeded-overlap case), while seeding the
                // bounded coverage grid so later motion never recharges it.
                newArea = std::max(0.0, overlap - previousOverlap);
                markDustCoverage(nebula, relativeEnd, relativeEnd, segment.radius, nullptr);
            } else {
                // Moving/grazing/reversing/overlapping horizons mark the
                // finite subregion grid; only newly covered cells are charged.
                markDustCoverage(nebula, relativeStart, relativeEnd, segment.radius, &newArea);
            }
            const double remainingArea = std::max(cloudArea - nebula.capturedArea, 0.0);
            newArea = std::clamp(newArea, 0.0, remainingArea);
            if (!(newArea > 0.0) || remainingArea <= 0.0) {
                continue;
            }
            const double fraction = std::min(1.0, newArea / remainingArea);
            const double captured = nebula.dust * fraction;
            if (!(captured > 0.0)) {
                continue;
            }
            nebula.dust = std::max(nebula.dust - captured, 0.0);
            nebula.capturedArea = std::min(cloudArea, nebula.capturedArea + newArea);
            dustCaptured_ += captured;
            if (segment.hole != nullptr) {
                segment.hole->consumedDust += captured;
            }
            // Very slow grazing can remove a negligible sliver every tick.
            // Report a capture event once the portion is meaningful rather
            // than flooding the bounded log (and the Viewer timeline).
            if (captured >= 1.0e-4 * std::max(nebula.initialDust, 1e-9)) {
                events_.push_back(Event{EventKind::DustCaptured, tick_, nebula.id,
                                        segmentEnd.x, segmentEnd.y, captured,
                                        segment.radius});
            }
            if (nebula.dust <= 1e-9 && !nebula.depletedReported) {
                nebula.depletedReported = true;
                events_.push_back(Event{EventKind::NebulaDepleted, tick_, nebula.id,
                                        nebula.position.x, nebula.position.y, 0.0,
                                        nebula.radius});
            }
        }
    }
    // Forget capture memory for horizons that no longer exist so it stays
    // bounded and does not affect later replay identity.
    for (Nebula &nebula : nebulae_) {
        nebula.horizonMemory.erase(
            std::remove_if(nebula.horizonMemory.begin(), nebula.horizonMemory.end(),
                           [&targets](const DustHorizonMemory &entry) {
                               for (const BlackHoleField &target : targets) {
                                   if (target.id == entry.horizonId) {
                                       return false;
                                   }
                               }
                               return true;
                           }),
            nebula.horizonMemory.end());
    }

    syncActiveTrajectories();
    // #81: strip outer material on close passes outside the horizon, then
    // move and accrete the resulting debris stream.
    std::vector<BlackHoleField> tidalTargets = buildTargets();
    stepTidalStripping(dtSeconds, tidalTargets, previousCenters);
    tidalTargets = buildTargets();
    if (stepDebris(dtSeconds, tidalTargets, trajectories)) {
        horizonMassGrew = true;
    }

    // End-of-step consistency: a horizon that grew while feeding during this
    // tick can now cover bodies that were outside its pre-meal radius when
    // their swept tests ran, or touch another horizon at its final position.
    // Resolve surviving matter and final-boundary contacts so no body is shown
    // inside or touching a horizon until the next tick.
    if (horizonMassGrew) {
        reconcileFinalHorizonBoundaries();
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
                                    hole.position.y, hole.mass, blackHoleHorizonRadius(hole.mass, config_)});
            blackHoles_.erase(blackHoles_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }

    updateBlackHoleHosts();
}

void World::reconcileHorizonContainment()
{
    std::vector<BlackHoleField> finalTargets;
    finalTargets.reserve(blackHoles_.size() + galaxies_.size());
    for (BlackHole &hole : blackHoles_) {
        const double radius = blackHoleHorizonRadius(hole.mass, config_);
        if (!(radius > 0.0)) {
            continue;
        }
        BlackHoleField target;
        target.id = hole.id;
        target.previous = hole.position;
        target.current = hole.position;
        target.velocity = hole.velocity;
        target.mass = hole.mass;
        target.radius = radius;
        target.hole = &hole;
        finalTargets.push_back(target);
    }
    for (Galaxy &galaxy : galaxies_) {
        if (galaxy.central.type != CentralMassType::BlackHole) {
            continue;
        }
        const double radius = blackHoleHorizonRadius(galaxy.central.mass, config_);
        if (!(radius > 0.0)) {
            continue;
        }
        BlackHoleField target;
        target.id = galaxy.central.id;
        target.previous = galaxy.central.position;
        target.current = galaxy.central.position;
        target.velocity = galaxy.velocity;
        target.mass = galaxy.central.mass;
        target.radius = radius;
        target.galaxy = &galaxy;
        finalTargets.push_back(target);
    }
    if (finalTargets.empty()) {
        return;
    }

    // Every pass that changes state removes at least one body, so the count of
    // existing bodies bounds the loop and prevents unbounded cascade work.
    const std::size_t maxPasses = starCount() + galaxies_.size() + debris_.size() + 1;
    for (std::size_t pass = 0; pass < maxPasses; ++pass) {
        for (BlackHoleField &target : finalTargets) {
            if (target.hole != nullptr) {
                target.mass = target.hole->mass;
                target.radius = blackHoleHorizonRadius(target.mass, config_);
            } else if (target.galaxy != nullptr) {
                target.mass = target.galaxy->central.mass;
                target.radius = blackHoleHorizonRadius(target.mass, config_);
            }
        }
        const auto containingTarget = [&](const Vec2 &point) -> BlackHoleField * {
            BlackHoleField *bestTarget = nullptr;
            for (BlackHoleField &target : finalTargets) {
                if (!(target.radius > 0.0)) {
                    continue;
                }
                // Cheap double bounding rejection before the exact static
                // long-double squared-distance rule. The margin preserves
                // exact boundary contact on the final comparison.
                const double reach = target.radius + 1e-9;
                if (std::fabs(point.x - target.current.x) > reach
                    || std::fabs(point.y - target.current.y) > reach) {
                    continue;
                }
                if (!pointInsideHorizon(point, target.current, target.radius)) {
                    continue;
                }
                if (bestTarget == nullptr || target.id < bestTarget->id) {
                    bestTarget = &target;
                }
            }
            return bestTarget;
        };
        bool changed = false;
        bool grew = false;
        for (Galaxy &galaxy : galaxies_) {
            if (galaxy.central.type != CentralMassType::DenseCore
                || !(galaxy.central.mass > 0.0)) {
                continue;
            }
            BlackHoleField *target = containingTarget(galaxy.central.position);
            if (target == nullptr) {
                continue;
            }
            const double coreMass = galaxy.central.mass;
            const Vec2 capturePoint = galaxy.central.position;
            const double captureRadius = target->radius;
            if (target->hole != nullptr) {
                const double before = target->hole->mass;
                feedBlackHole(*target->hole, coreMass, config_.blackHoleMaxGainPerGalaxy);
                if (target->hole->mass > before) grew = true;
                ++target->hole->consumedCores;
                target->mass = target->hole->mass;
            } else if (target->galaxy != nullptr) {
                const double before = target->galaxy->central.mass;
                const double gain = std::min(coreMass * config_.blackHoleFeedGain,
                                             config_.blackHoleMaxGainPerGalaxy);
                target->galaxy->central.mass = cappedMassGain(
                    target->galaxy->central.mass, gain, config_.blackHoleMaxMass);
                if (target->galaxy->central.mass > before) grew = true;
                target->mass = target->galaxy->central.mass;
            }
            target->radius = blackHoleHorizonRadius(target->mass, config_);
            galaxy.central.type = CentralMassType::Consumed;
            galaxy.central.mass = 0.0;
            galaxy.central.position = capturePoint;
            tidalStates_.erase(galaxy.central.id);
            ++denseCoresConsumed_;
            events_.push_back(Event{EventKind::DenseCoreConsumed, tick_,
                                    galaxy.central.id, capturePoint.x, capturePoint.y,
                                    coreMass, captureRadius});
            changed = true;
        }
        for (Galaxy &galaxy : galaxies_) {
            if (galaxy.stars.empty()) {
                continue;
            }
            std::vector<char> eaten(galaxy.stars.size(), 0);
            bool anyEaten = false;
            for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
                Star &star = galaxy.stars[s];
                BlackHoleField *target = containingTarget(star.position);
                if (target == nullptr) {
                    continue;
                }
                eaten[s] = 1;
                anyEaten = true;
                const Vec2 capturePoint = star.position;
                const double captureRadius = target->radius;
                if (target->hole != nullptr) {
                    const double before = target->hole->mass;
                    feedBlackHole(*target->hole, star.mass, config_.blackHoleMaxGainPerMeal);
                    if (target->hole->mass > before) grew = true;
                    ++target->hole->consumedStars;
                    target->mass = target->hole->mass;
                } else if (target->galaxy != nullptr) {
                    const double before = target->galaxy->central.mass;
                    const double gain = std::min(star.mass * config_.blackHoleFeedGain,
                                                 config_.blackHoleMaxGainPerMeal);
                    target->galaxy->central.mass = cappedMassGain(
                        target->galaxy->central.mass, gain, config_.blackHoleMaxMass);
                    if (target->galaxy->central.mass > before) grew = true;
                    target->mass = target->galaxy->central.mass;
                }
                target->radius = blackHoleHorizonRadius(target->mass, config_);
                ++starsConsumed_;
                appendEvent(Event{EventKind::StarConsumed, tick_, star.id,
                                  capturePoint.x, capturePoint.y, star.mass,
                                  captureRadius});
                tidalStates_.erase(star.id);
                changed = true;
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
        if (!debris_.empty()) {
            std::vector<Debris> kept;
            kept.reserve(debris_.size());
            for (const Debris &piece : debris_) {
                BlackHoleField *target = containingTarget(piece.position);
                if (target == nullptr) {
                    kept.push_back(piece);
                    continue;
                }
                if (target->hole != nullptr) {
                    target->hole->mass += piece.mass;
                    target->hole->secondsSinceMeal = 0.0;
                    grew = true;
                    target->mass = target->hole->mass;
                } else if (target->galaxy != nullptr) {
                    target->galaxy->central.mass += piece.mass;
                    grew = true;
                    target->mass = target->galaxy->central.mass;
                }
                target->radius = blackHoleHorizonRadius(target->mass, config_);
                ++debrisCapturedCount_;
                debrisCapturedMass_ += piece.mass;
                events_.push_back(Event{EventKind::DebrisCaptured, tick_, piece.id,
                                        piece.position.x, piece.position.y, piece.mass,
                                        target->radius});
                changed = true;
            }
            debris_.swap(kept);
        }
        if (!changed || !grew) {
            break;
        }
    }
}

void World::reconcileFinalHorizonBoundaries()
{
    // A horizon that grew from any feeding can newly contain matter or touch
    // another horizon. Resolve containment in bounded passes, then coalesce
    // any surviving final static contacts; a merger enlarges its product, so
    // repeat until neither consumes nor merges again.
    std::vector<std::pair<std::uint64_t, Vec2>> noPreviousCenters;
    std::vector<Vec2> noHolePrevious;
    std::vector<HorizonTrajectory> noTrajectories;
    for (;;) {
        reconcileHorizonContainment();
        if (!coalesceBlackHoles(0.0, noPreviousCenters, noHolePrevious,
                                noTrajectories, true)) {
            break;
        }
    }
}

void World::stepTidalStripping(double dtSeconds, const std::vector<BlackHoleField> &targets,
                               const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters)
{
    if (!config_.enableTidalStripping || !(config_.tidalDisruptionDose > 0.0)
        || !(dtSeconds > 0.0)) {
        return;
    }
    const double threshold = std::max(config_.tidalStrippingThreshold, 0.0);
    const double strength = std::max(config_.tidalStrippingStrength, 0.0);
    const double binding = std::max(config_.tidalSelfBinding, 1e-9);
    const double rate = std::max(config_.tidalStrippingRate, 0.0);
    const double chunkFraction = std::clamp(config_.tidalDebrisChunkFraction, 0.01, 1.0);
    if (!(strength > 0.0) || !(rate > 0.0)) {
        return;
    }

    const auto spawnDebris = [&](std::uint64_t sourceId, const Vec2 &position,
                                 const Vec2 &bodyVelocity, double sourceRadius,
                                 double massToDebris, const BlackHoleField &target) {
        if (!(massToDebris > 0.0)) {
            return;
        }
        const std::uint64_t pieces = std::max<std::uint64_t>(1, config_.tidalDebrisPieces);
        Vec2 radial = position - target.current;
        const double distance = radial.length();
        if (distance > 1e-9) {
            radial = radial * (1.0 / distance);
        } else {
            radial = Vec2{1.0, 0.0};
        }
        const Vec2 tangential = radial.perpendicular();
        const double clampedDistance = std::max(distance, target.radius + 1e-9);
        const double escapeSpeed = std::sqrt(
            2.0 * kGravitationalConstant * std::max(target.mass, 0.0) / clampedDistance);
        const Vec2 relativeVelocity = bodyVelocity - target.velocity;
        const double spread = std::max(sourceRadius, 0.25);
        double remainingMass = massToDebris;
        const double pieceMass = massToDebris / static_cast<double>(pieces);
        for (std::uint64_t i = 0; i < pieces; ++i) {
            const double mass = (i + 1 == pieces) ? remainingMass : pieceMass;
            if (!(mass > 0.0)) {
                continue;
            }
            remainingMass -= mass;
            const double q = pieces > 1
                ? -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(pieces - 1)
                : 0.0;
            Debris debris;
            debris.id = nextObjectId_++;
            debris.sourceId = sourceId;
            debris.mass = mass;
            debris.position = position + radial * (q * 0.65 * spread)
                + tangential * ((0.15 + 0.1 * static_cast<double>(i)) * spread);
            Vec2 relative;
            if (q < 0.0) {
                // The near side loses angular momentum and falls inward.
                relative = relativeVelocity * 0.35
                    + radial * ((q * 0.75 - 0.15) * escapeSpeed)
                    + tangential * (escapeSpeed * 0.15 * (1.0 + q));
            } else if (q > 0.0) {
                // The far side lags and is flung outward along the stream.
                relative = relativeVelocity
                    + radial * (escapeSpeed * (0.35 + 0.55 * q))
                    + tangential * (escapeSpeed * (0.25 + 0.35 * q));
            } else {
                relative = relativeVelocity * 0.7 + tangential * (escapeSpeed * 0.45);
            }
            debris.velocity = target.velocity + relative;
            debris.radius = 0.55 + std::sqrt(std::max(mass, 0.0)) * 0.2;
            debris.age = 0.0;
            debris.lifetime = config_.debrisLifetimeSeconds;
            debris_.push_back(debris);
        }
    };

    const auto evaluateTargets = [&](const Vec2 &previous, const Vec2 &current, double mass,
                                     double radius, const Galaxy *ownerGalaxy,
                                     const std::vector<const BlackHoleField *> &candidates,
                                     const BlackHoleField *&best, double &excess) {
        best = nullptr;
        excess = 0.0;
        // Negligible central-mass sentinels and massless remnants have no
        // outer envelope to strip.
        if (!(mass >= 1e-3) || !(radius > 0.0) || !(threshold > 0.0)) {
            return;
        }
        const double radiusCubed = radius * radius * radius;
        const double bodyFactor = strength * radiusCubed / (std::max(mass, 1e-12) * binding);
        double bestRatio = threshold;
        for (const BlackHoleField *candidate : candidates) {
            const BlackHoleField &target = *candidate;
            if (!(target.mass > 0.0) || !(target.radius > 0.0)) {
                continue;
            }
            // A central hole does not strip its own galaxy's swarm from the
            // inside; it strips passing bodies from other galaxies and any
            // body crossing a roaming hole's path (#81 flyby rule).
            if (target.galaxy != nullptr && target.galaxy == ownerGalaxy) {
                continue;
            }
            const Vec2 relStart = previous - target.previous;
            const Vec2 relEnd = current - target.current;
            const double closestSquared = segmentClosestDistanceSquared(relStart, relEnd);
            // Only material strictly outside the horizon is stripped here;
            // crossing the horizon is consumption, owned by #78/#79.
            if (!(closestSquared > target.radius * target.radius)) {
                continue;
            }
            // ratio = bodyFactor * target.mass / closest^3. Compare the cube
            // without roots for bodies far from the tidal zone.
            const double bound = bodyFactor * target.mass / threshold;
            if (!(bound > 0.0) || !std::isfinite(bound)) {
                continue;
            }
            if (closestSquared * closestSquared * closestSquared >= bound * bound) {
                continue;
            }
            const double closest = std::sqrt(closestSquared);
            const double ratio = bodyFactor * target.mass
                / (closestSquared * closest);
            if (!(ratio > bestRatio) || !std::isfinite(ratio)) {
                continue;
            }
            bestRatio = ratio;
            best = &target;
            excess = ratio - threshold;
        }
    };

    // Target culling per galaxy: a galaxy's swarm is only evaluated when a
    // non-own black hole can reach its stars with a tidal ratio above the
    // threshold. The bound uses a conservative small stellar mass so close
    // passes and fast crossings are never lost.
    const double cullMass = std::max(0.001, config_.minStarMass * 0.05);
    const double cullRadius = tidalStarRadius(cullMass);
    const double cullFactor = strength * cullRadius * cullRadius * cullRadius
        / (cullMass * binding * threshold);
    const auto candidateTargetsFor = [&](const Galaxy &galaxy) {
        std::vector<const BlackHoleField *> candidates;
        for (const BlackHoleField &target : targets) {
            if (!(target.mass > 0.0) || !(target.radius > 0.0)) {
                continue;
            }
            if (target.galaxy != nullptr && target.galaxy == &galaxy) {
                continue;
            }
            const double reachBound = std::cbrt(std::max(0.0, cullFactor * target.mass));
            const double range = std::max(galaxy.radius * 2.0, 1.0) + reachBound
                + target.radius;
            const double closestSquared = segmentClosestDistanceSquared(
                galaxy.center - target.previous, galaxy.center - target.current);
            if (closestSquared <= range * range) {
                candidates.push_back(&target);
            }
        }
        return candidates;
    };

    const auto stripMass = [&](std::uint64_t sourceId, const Vec2 &position,
                               const Vec2 &bodyVelocity, double sourceRadius,
                               double originMass, double &bodyMass, TidalBodyState &state,
                               const BlackHoleField &target, bool &disrupted) {
        const double fraction = std::clamp(state.damage / config_.tidalDisruptionDose, 0.0, 1.0);
        disrupted = fraction >= 1.0 - 1e-12;
        const double desiredMass = state.originMass * (1.0 - fraction);
        const double minChunk = std::max(state.originMass * chunkFraction, 1e-12);
        if (!(bodyMass > desiredMass + 1e-12)) {
            return;
        }
        if (!disrupted && (bodyMass - desiredMass) < minChunk) {
            return;
        }
        const double massToRemove = disrupted ? bodyMass : (bodyMass - desiredMass);
        bodyMass -= massToRemove;
        spawnDebris(sourceId, position, bodyVelocity, sourceRadius, massToRemove, target);
        ++tidalStripCount_;
        debrisStrippedMass_ += massToRemove;
        events_.push_back(Event{EventKind::TidalStripped, tick_, sourceId, position.x, position.y,
                                massToRemove, sourceRadius});
        if (disrupted || bodyMass <= 1e-12) {
            bodyMass = 0.0;
            ++tidalDisruptionCount_;
            events_.push_back(Event{EventKind::TidalDisrupted, tick_, sourceId, position.x,
                                    position.y, originMass, sourceRadius});
        }
    };

    const bool physical = config_.visualPrototype;

    // --- Stars -------------------------------------------------------------
    for (Galaxy &galaxy : galaxies_) {
        if (galaxy.stars.empty()) {
            continue;
        }
        const std::vector<const BlackHoleField *> candidates = candidateTargetsFor(galaxy);
        if (candidates.empty()) {
            continue;
        }
        std::vector<char> removed(galaxy.stars.size(), 0);
        bool anyRemoved = false;
        for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
            Star &star = galaxy.stars[s];
            const Vec2 starPrevious = physical
                ? star.position - star.velocity * dtSeconds
                : star.position - (star.velocity + galaxy.velocity) * dtSeconds;
            const Vec2 starVelocity = physical ? star.velocity : star.velocity + galaxy.velocity;
            const double radius = tidalStarRadius(star.mass);
            const BlackHoleField *best = nullptr;
            double excess = 0.0;
            evaluateTargets(starPrevious, star.position, star.mass, radius, &galaxy,
                            candidates, best, excess);
            if (best == nullptr) {
                continue;
            }
            auto it = tidalStates_.find(star.id);
            if (it == tidalStates_.end()) {
                TidalBodyState initial;
                initial.originMass = star.mass;
                it = tidalStates_.emplace(star.id, initial).first;
            }
            TidalBodyState &state = it->second;
            if (!(state.originMass > 0.0) || star.mass > state.originMass + 1e-9) {
                state = TidalBodyState{};
                state.originMass = star.mass;
            }
            state.damage += rate * excess * dtSeconds;
            bool disrupted = false;
            const double beforeMass = star.mass;
            stripMass(star.id, star.position, starVelocity, radius, state.originMass, star.mass,
                      state, *best, disrupted);
            if (star.mass != beforeMass && !star.neutronStar && star.lifeExpectancy == 0.0
                && star.whiteDwarfSince == 0.0) {
                // Derive the end of the luminous path from the pre-strip
                // mass. Once cooling starts, further mass loss cannot reset it.
                Star before = star;
                before.mass = beforeMass;
                const double lifetime = stellarEvolutionLifetime(before);
                if (lifetime > 0.0 && star.age >= lifetime)
                    star.whiteDwarfSince = lifetime;
            }
            if (star.mass != beforeMass && disrupted) {
                removed[s] = 1;
                anyRemoved = true;
                tidalStates_.erase(it);
            } else if (star.mass != beforeMass && star.mass <= 1e-12) {
                removed[s] = 1;
                anyRemoved = true;
                tidalStates_.erase(it);
            }
        }
        if (anyRemoved) {
            std::vector<Star> survivors;
            survivors.reserve(galaxy.stars.size());
            for (std::size_t s = 0; s < galaxy.stars.size(); ++s) {
                if (!removed[s]) {
                    survivors.push_back(galaxy.stars[s]);
                }
            }
            galaxy.stars.swap(survivors);
        }
    }

    // --- Dense cores (non-black-hole central masses) -----------------------
    for (Galaxy &galaxy : galaxies_) {
        CentralMass &core = galaxy.central;
        if (core.type == CentralMassType::BlackHole || core.type == CentralMassType::Consumed
            || !(core.mass > 0.0)) {
            continue;
        }
        const std::vector<const BlackHoleField *> coreCandidates = candidateTargetsFor(galaxy);
        Vec2 previous = core.position;
        for (const auto &entry : previousCenters) {
            if (entry.first == galaxy.id) {
                previous = entry.second;
                break;
            }
        }
        const double radius = tidalDenseCoreRadius(core.mass);
        const BlackHoleField *best = nullptr;
        double excess = 0.0;
        evaluateTargets(previous, core.position, core.mass, radius, &galaxy, coreCandidates,
                        best, excess);
        if (best == nullptr) {
            continue;
        }
        auto it = tidalStates_.find(core.id);
        if (it == tidalStates_.end()) {
            TidalBodyState initial;
            initial.originMass = core.mass;
            it = tidalStates_.emplace(core.id, initial).first;
        }
        TidalBodyState &state = it->second;
        if (!(state.originMass > 0.0) || core.mass > state.originMass + 1e-9) {
            state = TidalBodyState{};
            state.originMass = core.mass;
        }
        state.damage += rate * excess * dtSeconds;
        bool disrupted = false;
        const double beforeMass = core.mass;
        stripMass(core.id, core.position, galaxy.velocity, radius, state.originMass, core.mass,
                  state, *best, disrupted);
        if (core.mass != beforeMass && (disrupted || core.mass <= 1e-12)) {
            core.mass = 0.0;
            core.type = CentralMassType::Consumed;
            tidalStates_.erase(it);
        }
    }
}

bool World::stepDebris(double dtSeconds, const std::vector<BlackHoleField> &targets,
                       const std::vector<HorizonTrajectory> &trajectories)
{
    if (debris_.empty()) {
        return false;
    }
    bool horizonMassGrew = false;
    std::vector<Vec2> previous(debris_.size());
    for (std::size_t i = 0; i < debris_.size(); ++i) {
        Debris &piece = debris_[i];
        previous[i] = piece.position;
        Vec2 acceleration{0.0, 0.0};
        for (const BlackHoleField &target : targets) {
            if (!(target.mass > 0.0)) {
                continue;
            }
            const Vec2 delta = target.current - piece.position;
            const double softening = std::max(target.radius, 1.0);
            const double denom = delta.lengthSquared() + softening * softening;
            if (denom <= 1e-18) {
                continue;
            }
            acceleration += delta
                * (kGravitationalConstant * target.mass / (denom * std::sqrt(denom)));
        }
        piece.velocity += acceleration * dtSeconds;
        piece.position += piece.velocity * dtSeconds;
        piece.age += dtSeconds;
    }

    const WorldBounds bounds = sizing_.bounds;
    const bool hasBounds = sizing_.coveredArea > 0.0 && bounds.width() > 0.0
        && bounds.height() > 0.0;
    const double margin = std::max(config_.debrisEscapeMargin, 0.0);
    std::vector<Debris> kept;
    kept.reserve(debris_.size());
    for (std::size_t i = 0; i < debris_.size(); ++i) {
        Debris &piece = debris_[i];
        const HorizonHit hit = earliestHorizonHit(previous[i], piece.position, trajectories);
        if (hit.hit) {
            // Captured debris is credited in full (no feed-gain scaling or
            // shrinking clamp) so the surviving hole mass reconciles with the
            // DebrisCaptured event and debrisCapturedMass.
            if (hit.hole != nullptr) {
                hit.hole->mass += piece.mass;
                hit.hole->secondsSinceMeal = 0.0;
                horizonMassGrew = true;
            } else if (hit.galaxy != nullptr) {
                hit.galaxy->central.mass += piece.mass;
                horizonMassGrew = true;
            }
            ++debrisCapturedCount_;
            debrisCapturedMass_ += piece.mass;
            events_.push_back(Event{EventKind::DebrisCaptured, tick_, piece.id, hit.point.x,
                                    hit.point.y, piece.mass, hit.radius});
            continue;
        }
        const bool expired = piece.lifetime > 0.0 && piece.age >= piece.lifetime;
        const bool outside = hasBounds
            && (piece.position.x < bounds.minX - margin || piece.position.x > bounds.maxX + margin
                || piece.position.y < bounds.minY - margin
                || piece.position.y > bounds.maxY + margin);
        if (expired || outside) {
            ++debrisEscapedCount_;
            debrisEscapedMass_ += piece.mass;
            events_.push_back(Event{EventKind::DebrisEscaped, tick_, piece.id, piece.position.x,
                                    piece.position.y, piece.mass, piece.radius});
            continue;
        }
        kept.push_back(piece);
    }
    debris_.swap(kept);

    const std::size_t cap = static_cast<std::size_t>(config_.maxDebris);
    if (debris_.size() > cap) {
        const std::size_t excess = debris_.size() - cap;
        for (std::size_t i = 0; i < excess; ++i) {
            const Debris &piece = debris_[i];
            ++debrisEscapedCount_;
            debrisEscapedMass_ += piece.mass;
            events_.push_back(Event{EventKind::DebrisEscaped, tick_, piece.id, piece.position.x,
                                    piece.position.y, piece.mass, piece.radius});
        }
        debris_.erase(debris_.begin(),
                      debris_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
    return horizonMassGrew;
}

double World::debrisMass() const
{
    double total = 0.0;
    for (const Debris &piece : debris_) {
        total += piece.mass;
    }
    return total;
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
            holeScales.push_back(std::max(blackHoleHorizonRadius(hole.mass, config_), 1.0));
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
            const double reach = galaxy.radius + 8.0 * blackHoleHorizonRadius(hole.mass, config_);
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
                const double holeSoft = std::max(blackHoleHorizonRadius(hole->mass, config_), 1.0);
                const double denom = d2 + holeSoft * holeSoft;
                star.velocity +=
                    toHole * (-kGravitationalConstant * hole->mass / (denom * std::sqrt(denom)))
                    * dtSeconds;
            }
            star.position += (star.velocity + galaxy.velocity) * dtSeconds;
            star.age += dtSeconds;
        }

        // Diffuse remnants share the same gravity snapshot and integrator as
        // the Stars, but own their state independently of any compact core.
        for (SupernovaRemnant &remnant : galaxy.remnants) {
            if (physical) {
                Vec2 acceleration;
                for (const GalacticField &field : fields)
                    acceleration += field.pull(remnant.position);
                for (std::size_t i = 0; i < blackHoles_.size(); ++i) {
                    const BlackHole &hole = blackHoles_[i];
                    acceleration += softenedPull(hole.position - remnant.position,
                                                 hole.mass, holeScales[i]);
                }
                remnant.velocity += acceleration * dtSeconds;
                remnant.position += remnant.velocity * dtSeconds;
            } else {
                const Vec2 delta = remnant.position - center;
                const double r2 = delta.lengthSquared();
                if (r2 > 1e-18) {
                    const double denom = r2 + softeningSquared;
                    const Vec2 accel = delta * (-gm / (denom * std::sqrt(denom)));
                    remnant.velocity += accel * dtSeconds;
                }
                for (const BlackHole *hole : nearbyHoles) {
                    const Vec2 toHole = remnant.position - hole->position;
                    const double d2 = toHole.lengthSquared();
                    if (d2 <= 1e-18) {
                        continue;
                    }
                    const double holeSoft =
                        std::max(blackHoleHorizonRadius(hole->mass, config_), 1.0);
                    const double denom = d2 + holeSoft * holeSoft;
                    remnant.velocity +=
                        toHole * (-kGravitationalConstant * hole->mass
                                  / (denom * std::sqrt(denom))) * dtSeconds;
                }
                remnant.position += (remnant.velocity + galaxy.velocity) * dtSeconds;
            }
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

        enum class CollapseState : std::uint8_t { Surviving, Progenitor, NewCore };
        std::vector<CollapseState> states(galaxy.stars.size(), CollapseState::Surviving);
        for (std::size_t idx : doomed)
            states[idx] = CollapseState::Progenitor;

        const StarProjection projection(*this, galaxy);
        const auto horizons = projectionHorizons(*this);
        for (std::size_t idx : doomed) {
            const Star &star = galaxy.stars[idx];
            tidalStates_.erase(star.id);

            // The blast stays anchored at the displayed collapse point, while
            // the diffuse remnant inherits and integrates the progenitor's
            // actual physical position and velocity.
            const Vec2 collapsePosition = projection.position(star.position, horizons);
            SupernovaRemnant remnant;
            remnant.id = nextObjectId_++;
            remnant.position = star.position;
            remnant.velocity = star.velocity;
            remnant.lifetime = config_.supernovaRemnantLifetime;
            // Effective energy relative to collapse at the minimum progenitor
            // mass. Cap the response even for massive merger products.
            const double minimumMass = std::max(config_.massiveStarMassThreshold, 1e-3);
            // The assigned lifetime records the progenitor's evolutionary
            // track. A Star that has lost envelope mass can reach collapse
            // sooner than a Star born at its current mass, with a heavier core.
            const double nominalLifetime = computeStarLifespan(star.mass, config_);
            const double coreDevelopment =
                std::clamp(nominalLifetime / star.lifeExpectancy, 0.5, 2.0) - 1.0;
            remnant.explosionEnergy = std::clamp(
                (star.mass / minimumMass) * (1.0 + 0.18 * coreDevelopment), 1.0, 2.0);
            constexpr double referenceBlastScale = 80.0; // World units
            remnant.blastRadius = std::max(1.0, referenceBlastScale * config_.supernovaBlastRadiusFactor
                                                    * std::sqrt(remnant.explosionEnergy));

            ShockFront front;
            front.id = nextObjectId_++;
            front.position = collapsePosition;
            front.maxRadius = remnant.blastRadius;
            front.peakImpulse = config_.supernovaImpulse * remnant.explosionEnergy;
            front.ejectaId = remnant.id;

            const double progenitorMass = star.mass;
            events_.push_back(Event{EventKind::StarSupernova, tick_, star.id, collapsePosition.x,
                                    collapsePosition.y, progenitorMass, remnant.blastRadius});
            ++supernovaCount_;

            double retainedMass = 0.0;
            if (progenitorMass >= config_.blackHoleStarMassThreshold) {
                if (const BlackHole *hole = spawnBlackHole(star, galaxy))
                    retainedMass = hole->mass;
            } else {
                Star core;
                core.id = nextObjectId_++;
                const double coreMass = 1.2 + 0.08 * (progenitorMass - 8.0)
                    + 0.24 * coreDevelopment;
                core.mass = std::min(progenitorMass, std::clamp(coreMass, 1.1, 2.3));
                core.position = star.position;
                core.velocity = star.velocity;
                core.neutronStar = true;
                retainedMass = core.mass;
                front.sourceRemnantStarId = core.id;
                galaxy.stars[idx] = core;
                states[idx] = CollapseState::NewCore;
            }

            remnant.ejectedMass = std::max(0.0, progenitorMass - retainedMass);
            remnant.radius = remnant.blastRadius
                * (0.48 + 0.20 * std::clamp(remnant.ejectedMass / 12.0, 0.0, 1.0));
            galaxy.remnants.push_back(remnant);
            shockFronts_.push_back(std::move(front));
            events_.push_back(Event{EventKind::SupernovaDustCloud, tick_, remnant.id,
                                    collapsePosition.x, collapsePosition.y,
                                    remnant.ejectedMass, remnant.radius});
        }

        std::size_t survivors = 0;
        for (std::size_t i = 0; i < galaxy.stars.size(); ++i) {
            if (states[i] != CollapseState::Progenitor) {
                if (survivors != i)
                    galaxy.stars[survivors] = galaxy.stars[i];
                ++survivors;
            }
        }
        galaxy.stars.resize(survivors);
    }
}

namespace {

// Solve |start + t * motion| = innerRadius + t * growth over this Tick.
// The first root matters even if both endpoints are outside the front.
double firstShockContact(Vec2 start, Vec2 motion, double innerRadius, double growth)
{
    const double a = motion.lengthSquared() - growth * growth;
    const double b = 2.0 * (start.dot(motion) - innerRadius * growth);
    const double c = start.lengthSquared() - innerRadius * innerRadius;
    if (c == 0.0)
        return 0.0;
    if (a == 0.0)
        return b == 0.0 ? -1.0 : -c / b;
    const double discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0)
        return -1.0;
    const double q = -0.5 * (b + std::copysign(std::sqrt(discriminant), b));
    if (q == 0.0)
        return -1.0;
    const double first = std::min(q / a, c / q);
    return first >= 0.0 ? first : std::max(q / a, c / q);
}

} // namespace

// Generated IDs are dense in ordinary Runs. Keep those positions contiguous
// across host changes, with a sparse fallback for late IDs and planted Stars.
struct World::ShockPositions {
    std::vector<std::optional<Vec2>> indexed;
    std::pmr::monotonic_buffer_resource storage;
    std::pmr::unordered_map<std::uint64_t, Vec2> sparse{&storage};

    void insert(std::uint64_t id, Vec2 position)
    {
        if (id < indexed.size())
            indexed[id] = position;
        else
            sparse.emplace(id, position);
    }

    const Vec2 *find(std::uint64_t id) const
    {
        if (id < indexed.size())
            return indexed[id] ? &*indexed[id] : nullptr;
        const auto entry = sparse.find(id);
        return entry == sparse.end() ? nullptr : &entry->second;
    }
};

void World::stepShockFronts(double dtSeconds, std::size_t activeCount,
                            const ShockPositions &previousPositions)
{
    constexpr double expansionSeconds = kShockExpansionSeconds;
    struct FrontSweep {
        ShockFront &front;
        SupernovaRemnant *ejecta;
        double innerRadius;
        double growth;
        double activeFraction;
    };
    std::vector<FrontSweep> sweeps;
    sweeps.reserve(activeCount);
    for (std::size_t i = 0; i < activeCount; ++i) {
        ShockFront &front = shockFronts_[i];
        const double innerRadius = front.radius;
        front.age += dtSeconds;
        const double travel = front.maxRadius * (dtSeconds / expansionSeconds);
        front.radius = std::min(front.maxRadius, innerRadius + travel);
        const double growth = front.radius - innerRadius;
        SupernovaRemnant *ejecta = nullptr;
        for (Galaxy &galaxy : galaxies_) {
            const auto match = std::find_if(galaxy.remnants.begin(), galaxy.remnants.end(),
                [&](const SupernovaRemnant &remnant) { return remnant.id == front.ejectaId; });
            if (match != galaxy.remnants.end()) {
                ejecta = &*match;
                break;
            }
        }
        sweeps.push_back({front, ejecta, innerRadius, growth, std::min(1.0, growth / travel)});
    }

    const auto horizons = projectionHorizons(*this);
    for (Galaxy &galaxy : galaxies_) {
        const StarProjection projection(*this, galaxy);
        for (Star &star : galaxy.stars) {
            const Vec2 *previous = previousPositions.find(star.id);
            if (!previous)
                continue;
            const Vec2 projectedMotion = projection.position(star.position, horizons) - *previous;
            for (const FrontSweep &sweep : sweeps) {
                ShockFront &front = sweep.front;
                const Vec2 start = *previous - front.position;
                const Vec2 motion = projectedMotion * sweep.activeFraction;
                const Vec2 end = start + motion;

                // Reject sweeps outside the front's extent before solving for
                // contact. Each Star's endpoints are projected once per Tick.
                if (std::min(start.x, end.x) > front.radius
                    || std::max(start.x, end.x) < -front.radius
                    || std::min(start.y, end.y) > front.radius
                    || std::max(start.y, end.y) < -front.radius
                    || star.id == front.sourceRemnantStarId
                    || front.contactedStars.count(star.id) != 0)
                    continue;
                const double t = firstShockContact(start, motion, sweep.innerRadius, sweep.growth);
                if (t < 0.0 || t > 1.0)
                    continue;
                const Vec2 away = start + motion * t;
                const double distance = away.length();
                if (distance <= 1e-9)
                    continue;
                const double falloff = std::max(0.0, 1.0 - distance / front.maxRadius);
                star.velocity += away * (front.peakImpulse * falloff / distance);
                front.contactedStars.insert(star.id);
                if (sweep.ejecta) {
                    constexpr int count = SupernovaRemnant::sectorCount;
                    const double turn = std::atan2(away.y, away.x) / kTwoPi;
                    const int sector = (int(std::round(turn * count)) + count) % count;
                    auto &ignition = sweep.ejecta->ignition[sector];
                    if (ignition == 0.0)
                        ignition = 1.0 + sweep.ejecta->age - dtSeconds * (1.0 - t * sweep.activeFraction);
                }
            }
        }
    }
}

void World::stepStarMergers(double dtSeconds)
{
    (void)dtSeconds;
    if (!config_.enableStarMergers || cycle_.endgameReached()) {
        return;
    }
    std::size_t totalStars = 0;
    double maxMass = 0.0;
    for (const Galaxy &galaxy : galaxies_) {
        totalStars += galaxy.stars.size();
        for (const Star &star : galaxy.stars) {
            maxMass = std::max(maxMass, star.mass);
        }
    }
    if (totalStars < 2) {
        return;
    }

    const bool physical = config_.visualPrototype;
    struct Entry {
        std::size_t galaxy = 0;
        std::size_t star = 0;
        std::uint64_t id = 0;
    };
    std::vector<Entry> entries;
    entries.reserve(totalStars);
    for (std::size_t gi = 0; gi < galaxies_.size(); ++gi) {
        const Galaxy &galaxy = galaxies_[gi];
        for (std::size_t si = 0; si < galaxy.stars.size(); ++si) {
            entries.push_back({gi, si, galaxy.stars[si].id});
        }
    }

    const double cellSize = std::max(2.0 * starContactRadius(maxMass, config_), 1e-6);
    const auto cellOf = [cellSize](double value) {
        return static_cast<long long>(std::floor(value / cellSize));
    };
    const auto cellKey = [](long long cx, long long cy) {
        return (static_cast<std::uint64_t>(
                    static_cast<std::uint32_t>(static_cast<std::uint64_t>(cx)))
                   << 32)
            | static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(cy)));
    };

    // Open-addressed spatial buckets with entry chains; avoids a per-star
    // heap allocation in the dense Survey scene. Entries stay in stable
    // Galaxy/star order, so simultaneous mergers resolve deterministically.
    std::size_t tableSize = 4;
    while (tableSize < entries.size() * 2) {
        tableSize <<= 1;
    }
    std::vector<char> bucketOccupied(tableSize, 0);
    std::vector<std::uint64_t> bucketKeys(tableSize, 0);
    std::vector<std::uint32_t> bucketHeads(tableSize, 0);
    std::vector<std::uint32_t> nextEntry(entries.size(),
                                         std::numeric_limits<std::uint32_t>::max());
    const std::size_t mask = tableSize - 1;
    const auto slotForCell = [&](long long cx, long long cy) {
        return mixedCellSlot(cx, cy) & mask;
    };
    const auto slotFor = [&](const Vec2 &position) {
        const long long cx = cellOf(position.x);
        const long long cy = cellOf(position.y);
        return std::make_pair(cellKey(cx, cy), slotForCell(cx, cy));
    };
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Entry &entry = entries[i];
        const Vec2 &position = galaxies_[entry.galaxy].stars[entry.star].position;
        auto [key, slot] = slotFor(position);
        while (bucketOccupied[slot] && bucketKeys[slot] != key) {
            slot = (slot + 1) & mask;
        }
        if (!bucketOccupied[slot]) {
            bucketOccupied[slot] = 1;
            bucketKeys[slot] = key;
            bucketHeads[slot] = static_cast<std::uint32_t>(i);
        } else {
            nextEntry[i] = bucketHeads[slot];
            bucketHeads[slot] = static_cast<std::uint32_t>(i);
        }
    }

    std::vector<char> processed(entries.size(), 0);
    std::vector<char> removed(entries.size(), 0);
    std::vector<char> touchedGalaxy(galaxies_.size(), 0);
    std::vector<std::vector<Star>> additions(galaxies_.size());
    bool anyRemoved = false;

    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (processed[i]) {
            continue;
        }
        const Entry &entry = entries[i];
        const Galaxy &galaxy = galaxies_[entry.galaxy];
        const Star &star = galaxy.stars[entry.star];
        const long long cx = cellOf(star.position.x);
        const long long cy = cellOf(star.position.y);
        std::size_t partner = entries.size();
        std::uint64_t partnerId = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const long long qx = cx + dx;
                const long long qy = cy + dy;
                const std::uint64_t key = cellKey(qx, qy);
                std::size_t slot = slotForCell(qx, qy);
                while (bucketOccupied[slot] && bucketKeys[slot] != key) {
                    slot = (slot + 1) & mask;
                }
                if (!bucketOccupied[slot]) {
                    continue;
                }
                for (std::uint32_t j = bucketHeads[slot];
                     j != std::numeric_limits<std::uint32_t>::max();
                     j = nextEntry[j]) {
                    if (j <= i || processed[j]) {
                        continue;
                    }
                    const Entry &otherEntry = entries[j];
                    if (partner != entries.size() && otherEntry.id >= partnerId) {
                        continue;
                    }
                    const Star &other = galaxies_[otherEntry.galaxy].stars[otherEntry.star];
                    const Vec2 delta = other.position - star.position;
                    const double separationSquared = delta.lengthSquared();
                    const double contact = starContactRadius(star.mass, config_)
                        + starContactRadius(other.mass, config_);
                    if (separationSquared > contact * contact) {
                        continue;
                    }
                    const double separation = std::max(std::sqrt(separationSquared), 1e-9);
                    const double bindingDistance = std::max(separation, contact);
                    const Vec2 relativeVelocity = starWorldVelocity(galaxy, star, physical)
                        - starWorldVelocity(galaxies_[otherEntry.galaxy], other, physical);
                    const double escapeSquared = 2.0 * kGravitationalConstant
                        * (star.mass + other.mass) / bindingDistance;
                    if (!(relativeVelocity.lengthSquared() < escapeSquared)) {
                        continue;
                    }
                    partner = j;
                    partnerId = otherEntry.id;
                }
            }
        }
        if (partner == entries.size()) {
            continue;
        }

        const Entry &otherEntry = entries[partner];
        const Star &other = galaxies_[otherEntry.galaxy].stars[otherEntry.star];
        const std::size_t heavyIndex = star.mass >= other.mass ? i : partner;
        const Entry &heavyEntry = entries[heavyIndex];
        const Star heavyStar = galaxies_[heavyEntry.galaxy].stars[heavyEntry.star];
        const double combinedMass = star.mass + other.mass;
        const Vec2 position = (star.position * star.mass + other.position * other.mass)
            / combinedMass;
        const Vec2 worldVelocity = (starWorldVelocity(galaxy, star, physical) * star.mass
                                    + starWorldVelocity(galaxies_[otherEntry.galaxy], other, physical)
                                        * other.mass)
            / combinedMass;
        const double separation = (star.position - other.position).length();
        const bool collapses = combinedMass >= config_.blackHoleStarMassThreshold;

        processed[i] = 1;
        processed[partner] = 1;

        if (collapses
            && (!config_.enableBlackHoles || blackHoles_.size() >= config_.maxBlackHoles)) {
            // The pair stays intact and may merge later if capacity frees up.
            continue;
        }

        ++starMergers_;
        tidalStates_.erase(star.id);
        tidalStates_.erase(other.id);
        if (!collapses) {
            const auto progress = [](const Star &member) {
                return member.lifeExpectancy > 0.0
                    ? std::clamp(member.age / member.lifeExpectancy, 0.0, 1.0)
                    : 0.0;
            };
            const double spent = (star.mass * progress(star) + other.mass * progress(other))
                / combinedMass;
            const double lifeExpectancy = computeStarLifespan(combinedMass, config_);
            const double age = spent * lifeExpectancy;

            std::size_t targetGalaxy = heavyEntry.galaxy;
            bool ejected = false;
            if (entry.galaxy != otherEntry.galaxy) {
                const double energyA = galaxyBindingEnergy(galaxies_[entry.galaxy], position, worldVelocity);
                const double energyB = galaxyBindingEnergy(galaxies_[otherEntry.galaxy], position, worldVelocity);
                if (energyA < 0.0 && energyB < 0.0) {
                    targetGalaxy = energyA <= energyB ? entry.galaxy : otherEntry.galaxy;
                } else if (energyA < 0.0) {
                    targetGalaxy = entry.galaxy;
                } else if (energyB < 0.0) {
                    targetGalaxy = otherEntry.galaxy;
                } else {
                    ejected = true;
                }
            }

            Star product = heavyStar;
            product.mass = combinedMass;
            product.position = position;
            product.age = age;
            product.lifeExpectancy = lifeExpectancy;
            product.supernovaEmitted = false;
            product.neutronStar = false;
            product.whiteDwarfSince = 0.0;
            product.flung = ejected;
            product.bornInStarburst = false;
            product.velocity = physical ? worldVelocity
                                        : worldVelocity - galaxies_[targetGalaxy].velocity;

            events_.push_back(Event{EventKind::StarMerged, tick_, product.id, position.x, position.y,
                                    combinedMass, separation});
            if (ejected) {
                appendEvent(Event{EventKind::StarFlung, tick_, product.id, position.x,
                                  position.y, combinedMass, 0.0});
            }

            if (entry.galaxy == otherEntry.galaxy) {
                galaxies_[heavyEntry.galaxy].stars[heavyEntry.star] = product;
                const std::size_t lighterIndex = heavyIndex == i ? partner : i;
                removed[lighterIndex] = 1;
                touchedGalaxy[heavyEntry.galaxy] = 1;
            } else {
                removed[i] = 1;
                removed[partner] = 1;
                touchedGalaxy[entry.galaxy] = 1;
                touchedGalaxy[otherEntry.galaxy] = 1;
                touchedGalaxy[targetGalaxy] = 1;
                additions[targetGalaxy].push_back(product);
            }
            anyRemoved = true;
        } else {
            events_.push_back(Event{EventKind::StarMerged, tick_, heavyStar.id, position.x, position.y,
                                    combinedMass, separation});
            removed[i] = 1;
            removed[partner] = 1;
            touchedGalaxy[entry.galaxy] = 1;
            touchedGalaxy[otherEntry.galaxy] = 1;
            anyRemoved = true;
            Galaxy &originGalaxy = galaxies_[heavyEntry.galaxy];
            spawnBlackHoleAtMass(combinedMass, position, originGalaxy, &worldVelocity);
        }
    }

    if (!anyRemoved) {
        return;
    }

    std::vector<std::vector<char>> removedLocal(galaxies_.size());
    for (std::size_t gi = 0; gi < galaxies_.size(); ++gi) {
        if (touchedGalaxy[gi]) {
            removedLocal[gi].assign(galaxies_[gi].stars.size(), 0);
        }
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (!removed[i]) {
            continue;
        }
        const Entry &entry = entries[i];
        removedLocal[entry.galaxy][entry.star] = 1;
    }
    for (std::size_t gi = 0; gi < galaxies_.size(); ++gi) {
        if (!touchedGalaxy[gi]) {
            continue;
        }
        Galaxy &galaxy = galaxies_[gi];
        std::vector<Star> survivors;
        survivors.reserve(galaxy.stars.size() + additions[gi].size());
        for (std::size_t si = 0; si < galaxy.stars.size(); ++si) {
            if (!removedLocal[gi][si]) {
                survivors.push_back(galaxy.stars[si]);
            }
        }
        for (const Star &added : additions[gi]) {
            survivors.push_back(added);
        }
        galaxy.stars.swap(survivors);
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
    if (galaxies_.empty() && blackHoles_.empty() && shockFronts_.empty()
        && shockGlows_.empty()) {
        return;
    }

    // Retain the final radius for the Frame on the Tick that reaches it.
    // Finished physical fronts hand off to the presentation-only ring tail,
    // which keeps the same id and frozen reach without sweeping Stars.
    for (auto it = shockFronts_.begin(); it != shockFronts_.end();) {
        if (it->radius >= it->maxRadius) {
            shockGlows_.push_back(ShockGlow{it->id, it->position, it->maxRadius,
                                            it->age});
            it = shockFronts_.erase(it);
        } else {
            ++it;
        }
    }
    for (ShockGlow &glow : shockGlows_) {
        glow.age += dtSeconds;
    }
    shockGlows_.erase(std::remove_if(shockGlows_.begin(), shockGlows_.end(),
                                     [](const ShockGlow &glow) {
                                         return glow.age >= kShockVisualSeconds;
                                     }),
                      shockGlows_.end());
    const std::size_t activeFronts = shockFronts_.size();
    ShockPositions previousPositions;
    if (activeFronts > 0) {
        // Bound the direct index even after long Runs with many retired IDs.
        previousPositions.indexed.resize(std::min<std::uint64_t>(nextObjectId_, 2 * starCount()));
        const auto horizons = projectionHorizons(*this);
        for (const Galaxy &galaxy : galaxies_) {
            const StarProjection projection(*this, galaxy);
            for (const Star &star : galaxy.stars)
                previousPositions.insert(star.id, projection.position(star.position, horizons));
        }
    }

    ++tick_;
    elapsed_ += dtSeconds;
    const std::size_t eventsBefore = events_.size();
    const std::uint64_t starsFormedBefore = starsFormed_;
    const std::uint64_t galaxiesFormedBefore = galaxiesFormedDuringRun_;
    const std::uint64_t starMergersBefore = starMergers_;

    stepRemnants(dtSeconds);
    // Capture each galaxy's pre-step center before Galaxy motion so a central
    // black hole crossing uses its true swept path.
    centralBodies_.clear();
    std::vector<std::pair<std::uint64_t, Vec2>> previousCenters;
    if (config_.enableBlackHoles) {
        previousCenters.reserve(galaxies_.size());
        for (const Galaxy &galaxy : galaxies_) {
            previousCenters.emplace_back(galaxy.id, galaxy.central.position);
        }
        beginCentralTracks(previousCenters);
    }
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
        stepBlackHoles(dtSeconds, previousCenters);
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

    // Births after the black-hole pass can land inside an already published
    // horizon. Reconcile them in the same tick when any Star was created or
    // moved by a spawn path (ordinary formation, Starburst, condensation, or
    // stellar merger).
    if (config_.enableBlackHoles
        && (starsFormed_ != starsFormedBefore
            || galaxiesFormedDuringRun_ != galaxiesFormedBefore
            || starMergers_ != starMergersBefore)) {
        reconcileFinalHorizonBoundaries();
    }

    // One-hour cycle: phases, dust depletion, endgame and big-bang restart.
    if (cycle_.advance(dtSeconds, *this)) {
        restartUniverse();
    } else if (activeFronts > 0) {
        // Use the final positions, including any movement during collapse.
        stepShockFronts(dtSeconds, activeFronts, previousPositions);
    }

    // Nothing records the tick itself: tick() is the record of time. Count
    // what this step appended, then keep the log bounded.
    eventsAppended_ += static_cast<std::uint64_t>(events_.size() - eventsBefore);
    trimEvents();
}

void World::appendEvent(const Event &event)
{
    if (!recordRoutineStarEvents_ && isRoutineStarEventKind(event.kind)) {
        return;
    }
    events_.push_back(event);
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

    World fresh = generate(geometry_, nextSeed, config_);
    fresh.recordRoutineStarEvents_ = recordRoutineStarEvents_;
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
    std::size_t count = 0;
    for (const Galaxy &galaxy : galaxies_) {
        if (galaxy.central.type != CentralMassType::Consumed && galaxy.central.mass > 0.0) {
            ++count;
        }
    }
    return count;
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
    hash = fnvMixU64(hash, blackHoleMergers_);
    hash = fnvMixU64(hash, starsConsumed_);
    hash = fnvMixU64(hash, denseCoresConsumed_);
    hash = fnvMixU64(hash, galaxiesConsumed_);
    hash = fnvMixU64(hash, galaxyMerges_);
    hash = fnvMixU64(hash, galaxiesFormedDuringRun_);
    hash = fnvMixU64(hash, starMergers_);
    hash = fnvMixU64(hash, tidalStripCount_);
    hash = fnvMixU64(hash, tidalDisruptionCount_);
    hash = fnvMixU64(hash, debrisCapturedCount_);
    hash = fnvMixU64(hash, debrisEscapedCount_);
    hash = fnvMixDouble(hash, debrisStrippedMass_);
    hash = fnvMixDouble(hash, debrisCapturedMass_);
    hash = fnvMixDouble(hash, debrisEscapedMass_);
    hash = fnvMixDouble(hash, initialDust_);
    hash = fnvMixDouble(hash, dustCaptured_);

    for (const Debris &piece : debris_) {
        hash = fnvMixU64(hash, piece.id);
        hash = fnvMixU64(hash, piece.sourceId);
        hash = fnvMixDouble(hash, piece.mass);
        hash = fnvMixDouble(hash, piece.position.x);
        hash = fnvMixDouble(hash, piece.position.y);
        hash = fnvMixDouble(hash, piece.velocity.x);
        hash = fnvMixDouble(hash, piece.velocity.y);
        hash = fnvMixDouble(hash, piece.radius);
        hash = fnvMixDouble(hash, piece.age);
        hash = fnvMixDouble(hash, piece.lifetime);
    }
    for (const auto &entry : tidalStates_) {
        hash = fnvMixU64(hash, entry.first);
        hash = fnvMixDouble(hash, entry.second.damage);
        hash = fnvMixDouble(hash, entry.second.originMass);
    }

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
            hash = fnvMixU64(hash, star.neutronStar ? 1u : 0u);
            hash = fnvMixDouble(hash, star.whiteDwarfSince);
            hash = fnvMixU64(hash, star.flung ? 1u : 0u);
            hash = fnvMixU64(hash, star.bornInStarburst ? 1u : 0u);
        }

        for (const SupernovaRemnant &remnant : galaxy.remnants) {
            hash = fnvMixU64(hash, remnant.id);
            hash = fnvMixDouble(hash, remnant.position.x);
            hash = fnvMixDouble(hash, remnant.position.y);
            hash = fnvMixDouble(hash, remnant.velocity.x);
            hash = fnvMixDouble(hash, remnant.velocity.y);
            hash = fnvMixDouble(hash, remnant.radius);
            hash = fnvMixDouble(hash, remnant.age);
            hash = fnvMixDouble(hash, remnant.lifetime);
            hash = fnvMixDouble(hash, remnant.explosionEnergy);
            hash = fnvMixDouble(hash, remnant.ejectedMass);
            hash = fnvMixDouble(hash, remnant.blastRadius);
            for (double ignition : remnant.ignition)
                hash = fnvMixDouble(hash, ignition);
        }
    }

    hash = fnvMixU64(hash, shockFronts_.size());
    for (const ShockFront &front : shockFronts_) {
        hash = fnvMixU64(hash, front.id);
        hash = fnvMixDouble(hash, front.position.x);
        hash = fnvMixDouble(hash, front.position.y);
        hash = fnvMixDouble(hash, front.radius);
        hash = fnvMixDouble(hash, front.maxRadius);
        hash = fnvMixDouble(hash, front.age);
        hash = fnvMixDouble(hash, front.peakImpulse);
        hash = fnvMixU64(hash, front.ejectaId);
        hash = fnvMixU64(hash, front.sourceRemnantStarId);
        hash = fnvMixU64(hash, front.contactedStars.size());
        for (const std::uint64_t id : front.contactedStars)
            hash = fnvMixU64(hash, id);
    }
    hash = fnvMixU64(hash, shockGlows_.size());
    for (const ShockGlow &glow : shockGlows_) {
        hash = fnvMixU64(hash, glow.id);
        hash = fnvMixDouble(hash, glow.position.x);
        hash = fnvMixDouble(hash, glow.position.y);
        hash = fnvMixDouble(hash, glow.radius);
        hash = fnvMixDouble(hash, glow.age);
    }

    for (const Nebula &nebula : nebulae_) {
        hash = fnvMixU64(hash, nebula.id);
        hash = fnvMixDouble(hash, nebula.position.x);
        hash = fnvMixDouble(hash, nebula.position.y);
        hash = fnvMixDouble(hash, nebula.radius);
        hash = fnvMixDouble(hash, nebula.dust);
        hash = fnvMixDouble(hash, nebula.initialDust);
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(nebula.appearanceType));
        hash = fnvMixU64(hash, nebula.appearanceSeed);
        hash = fnvMixDouble(hash, nebula.entranceDelay);
        hash = fnvMixU64(hash, nebula.depletedReported ? 1u : 0u);
        hash = fnvMixU64(hash, nebula.galaxySeeded ? 1u : 0u);
        hash = fnvMixDouble(hash, nebula.starburstEndsAt);
        hash = fnvMixDouble(hash, nebula.nextStarburstBirthAt);
        hash = fnvMixDouble(hash, nebula.capturedArea);
        hash = fnvMixDouble(hash, nebula.dustCoverageSampleScale);
        hash = fnvMixU64(hash, static_cast<std::uint64_t>(nebula.dustCoverageBits.size()));
        for (const std::uint64_t word : nebula.dustCoverageBits) {
            hash = fnvMixU64(hash, word);
        }
        for (const DustHorizonMemory &entry : nebula.horizonMemory) {
            hash = fnvMixU64(hash, entry.horizonId);
            hash = fnvMixDouble(hash, entry.center.x);
            hash = fnvMixDouble(hash, entry.center.y);
            hash = fnvMixDouble(hash, entry.radius);
            hash = fnvMixDouble(hash, entry.overlapArea);
        }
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
        hash = fnvMixU64(hash, hole.consumedCores);
        hash = fnvMixDouble(hash, hole.consumedDust);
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
