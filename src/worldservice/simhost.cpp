#include "worldservice/simhost.h"

#include "core/galaxy.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace gc {

namespace {

// Same render mapping as src/core/viewmodel.cpp (kept service-side so the core
// stays untouched and single-owner in its own ticket).

ObjectState toState(const galactic::Star &star)
{
    ObjectState state;
    state.id = star.id;
    state.kind = RenderKind::Star;
    state.x = star.position.x;
    state.y = star.position.y;
    state.radius = 0.4 + std::sqrt(std::max(star.mass, 0.0)) * 0.18;
    state.brightness = std::clamp(1.0 - star.age / 1800.0, 0.15, 1.0);
    return state;
}

ObjectState toState(const galactic::CentralMass &central)
{
    ObjectState state;
    state.id = central.id;
    state.kind = RenderKind::CentralMass;
    state.x = central.position.x;
    state.y = central.position.y;
    state.radius = 1.5 + std::log10(std::max(central.mass, 1.0)) * 0.6;
    state.brightness = 1.0;
    return state;
}

ObjectState toState(const galactic::BlackHole &hole)
{
    ObjectState state;
    state.id = hole.id;
    state.kind = RenderKind::BlackHole;
    state.x = hole.position.x;
    state.y = hole.position.y;
    state.radius = 1.8 + std::cbrt(std::max(hole.mass, 0.0)) * 1.6;
    state.brightness = 1.0;
    // Violet rim so a hole reads as an absence of light, not a star.
    state.red = 0.55;
    state.green = 0.35;
    state.blue = 0.95;
    return state;
}

ObjectState toState(const galactic::Nebula &nebula)
{
    ObjectState state;
    state.id = nebula.id;
    state.kind = RenderKind::Nebula;
    state.x = nebula.position.x;
    state.y = nebula.position.y;
    const double fraction = nebula.brightness();
    state.radius = nebula.radius * (0.65 + 0.35 * fraction);
    state.brightness = std::clamp(0.08 + 0.92 * fraction, 0.0, 1.0);
    state.red = 0.55;
    state.green = 0.45;
    state.blue = 0.85;
    return state;
}

ObjectState toState(const galactic::SupernovaRemnant &remnant)
{
    ObjectState state;
    state.id = remnant.id;
    state.kind = RenderKind::SupernovaRemnant;
    state.x = remnant.position.x;
    state.y = remnant.position.y;
    state.radius = remnant.radius * (1.0 + 0.6 * (remnant.age / std::max(remnant.lifetime, 1e-9)));
    state.brightness = std::clamp(remnant.brightness(), 0.0, 1.0);
    state.red = 1.0;
    state.green = 0.55;
    state.blue = 0.4;
    return state;
}

bool sameState(const ObjectState &a, const ObjectState &b)
{
    return a.kind == b.kind && a.x == b.x && a.y == b.y && a.radius == b.radius
        && a.brightness == b.brightness && a.red == b.red && a.green == b.green
        && a.blue == b.blue;
}

} // namespace

const char *kindName(RenderKind kind)
{
    switch (kind) {
    case RenderKind::Star:
        return "star";
    case RenderKind::CentralMass:
        return "central";
    case RenderKind::Nebula:
        return "nebula";
    case RenderKind::SupernovaRemnant:
        return "supernova-remnant";
    case RenderKind::BlackHole:
        return "blackhole";
    }
    return "star";
}

QVariantMap objectToMap(const ObjectState &object)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::number(object.id));
    map.insert(QStringLiteral("kind"), QString::fromLatin1(kindName(object.kind)));
    map.insert(QStringLiteral("x"), object.x);
    map.insert(QStringLiteral("y"), object.y);
    map.insert(QStringLiteral("radius"), object.radius);
    map.insert(QStringLiteral("brightness"), object.brightness);
    map.insert(QStringLiteral("r"), object.red);
    map.insert(QStringLiteral("g"), object.green);
    map.insert(QStringLiteral("b"), object.blue);
    return map;
}

QVariantMap tombstonesToMap(std::uint64_t id, RenderKind kind)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::number(id));
    map.insert(QStringLiteral("kind"), QString::fromLatin1(kindName(kind)));
    map.insert(QStringLiteral("removed"), true);
    return map;
}

SimulationHost::SimulationHost(const galactic::Topology &topology, std::uint64_t seed,
                               const galactic::WorldConfig &config)
    : world_(galactic::World::generate(topology, seed, config))
{
}

void SimulationHost::advanceTo(double elapsedSeconds, double maxBacklogSeconds)
{
    // Real time is scaled by the debug multiplier into simulated time; the
    // fixed logical timestep itself is never scaled (#11).
    double realDelta = elapsedSeconds - realClockSeconds_;
    realClockSeconds_ = elapsedSeconds;
    if (!(realDelta > 0.0) || !std::isfinite(realDelta)) {
        return;
    }
    simulatedClockSeconds_ += realDelta * speedControl_.speed();
    const double target = simulatedClockSeconds_;
    if (target <= steppedTo_ + galactic::kFixedTimestepSeconds) {
        return;
    }
    // Bound catch-up: after a stall, resume from at most maxBacklog behind
    // rather than replaying the whole gap.
    if (target - steppedTo_ > maxBacklogSeconds) {
        steppedTo_ = target - maxBacklogSeconds;
    }
    const double step = galactic::kFixedTimestepSeconds;
    // Guard against pathological loops if a caller passes non-finite time.
    int guard = 0;
    const int guardLimit = static_cast<int>(maxBacklogSeconds / step) + 8;
    while (steppedTo_ + step <= target && guard++ < guardLimit) {
        world_.step();
        steppedTo_ += step;
    }
}

bool SimulationHost::publishDue(double nowSeconds, double intervalSeconds) const
{
    if (world_.tick() <= publishedTick_) {
        return false;
    }
    return (nowSeconds - lastPublishSeconds_) >= intervalSeconds;
}

void SimulationHost::collect(std::vector<ObjectState> &out) const
{
    out.clear();
    std::uint64_t count = world_.blackHoles().size() + world_.nebulae().size();
    for (const galactic::Galaxy &galaxy : world_.galaxies()) {
        count += galaxy.stars.size() + 1 + galaxy.remnants.size();
    }
    out.reserve(static_cast<std::size_t>(count));
    // Deterministic order: galaxies (central, stars, remnants), then black
    // holes, then nebulae. The change log and tombstones inherit this order.
    for (const galactic::Galaxy &galaxy : world_.galaxies()) {
        out.push_back(toState(galaxy.central));
        for (const galactic::Star &star : galaxy.stars) {
            out.push_back(toState(star));
        }
        for (const galactic::SupernovaRemnant &remnant : galaxy.remnants) {
            if (remnant.alive()) {
                out.push_back(toState(remnant));
            }
        }
    }
    for (const galactic::BlackHole &hole : world_.blackHoles()) {
        out.push_back(toState(hole));
    }
    for (const galactic::Nebula &nebula : world_.nebulae()) {
        out.push_back(toState(nebula));
    }
}

PublishFrame SimulationHost::publish(double nowSeconds)
{
    std::vector<ObjectState> current;
    collect(current);

    PublishFrame frame;
    frame.tick = world_.tick();
    frame.elapsedUsec = static_cast<qulonglong>(world_.elapsedSeconds() * 1.0e6);
    frame.all.reserve(static_cast<int>(current.size()));
    frame.changed.reserve(static_cast<int>(current.size()));

    // Removal tombstones first, in id order, so a delta replays
    // deterministically and a client drops gone objects before applying the
    // rest of the same frame.
    std::unordered_set<std::uint64_t> currentIds;
    currentIds.reserve(current.size());
    for (const ObjectState &object : current) {
        currentIds.insert(object.id);
    }
    std::vector<std::uint64_t> removed;
    removed.reserve(lastPublished_.size());
    for (const auto &entry : lastPublished_) {
        if (currentIds.count(entry.first) == 0) {
            removed.push_back(entry.first);
        }
    }
    std::sort(removed.begin(), removed.end());
    for (const std::uint64_t id : removed) {
        const auto it = lastPublished_.find(id);
        frame.changed.push_back(tombstonesToMap(id, it->second.kind));
        lastPublished_.erase(it);
    }

    for (const ObjectState &object : current) {
        const auto it = lastPublished_.find(object.id);
        if (it == lastPublished_.end() || !sameState(it->second, object)) {
            frame.changed.push_back(objectToMap(object));
        }
        lastPublished_[object.id] = object;
        frame.all.push_back(objectToMap(object));
    }

    publishedObjects_ = frame.all;
    publishedTick_ = frame.tick;
    publishedElapsedUsec_ = frame.elapsedUsec;
    ++revision_;
    lastPublishSeconds_ = nowSeconds;
    return frame;
}

} // namespace gc
