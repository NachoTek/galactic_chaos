#include "worldservice/simhost.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace gc {

namespace {

bool sameState(const galactic::RenderObject &a, const galactic::RenderObject &b)
{
    return a.kind == b.kind && a.x == b.x && a.y == b.y && a.radius == b.radius
        && a.brightness == b.brightness && a.red == b.red && a.green == b.green
        && a.blue == b.blue;
}

} // namespace

const char *kindName(galactic::RenderKind kind)
{
    switch (kind) {
    case galactic::RenderKind::Star:
        return "star";
    case galactic::RenderKind::CentralMass:
        return "central";
    case galactic::RenderKind::Nebula:
        return "nebula";
    case galactic::RenderKind::SupernovaRemnant:
        return "supernova-remnant";
    case galactic::RenderKind::BlackHole:
        return "blackhole";
    }
    return "star";
}

QVariantMap objectToMap(const galactic::RenderObject &object)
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

QVariantMap tombstonesToMap(std::uint64_t id, galactic::RenderKind kind)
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

void SimulationHost::collect(std::vector<galactic::RenderObject> &out) const
{
    out.clear();
    const galactic::RenderFrame frame = galactic::buildViewModel(world_);

    // Index the rendered objects by id so the published order matches the
    // documented seam order: each galaxy's central mass, stars and alive
    // supernova remnants, then World-level black holes, then nebulae.
    std::unordered_map<std::uint64_t, galactic::RenderObject> byId;
    byId.reserve(frame.objects.size() + frame.clouds.size());
    for (const galactic::RenderObject &object : frame.objects) {
        byId[object.id] = object;
    }
    for (const galactic::RenderObject &cloud : frame.clouds) {
        byId[cloud.id] = cloud;
    }

    for (const galactic::Galaxy &galaxy : world_.galaxies()) {
        const auto central = byId.find(galaxy.central.id);
        if (central != byId.end()) {
            out.push_back(central->second);
        }
        for (const galactic::Star &star : galaxy.stars) {
            const auto it = byId.find(star.id);
            if (it != byId.end()) {
                out.push_back(it->second);
            }
        }
        for (const galactic::SupernovaRemnant &remnant : galaxy.remnants) {
            if (!remnant.alive()) {
                continue;
            }
            const auto it = byId.find(remnant.id);
            if (it != byId.end()) {
                out.push_back(it->second);
            }
        }
    }
    for (const galactic::BlackHole &hole : world_.blackHoles()) {
        const auto it = byId.find(hole.id);
        if (it != byId.end()) {
            out.push_back(it->second);
        }
    }
    for (const galactic::Nebula &nebula : world_.nebulae()) {
        const auto it = byId.find(nebula.id);
        if (it != byId.end()) {
            out.push_back(it->second);
        }
    }
}

PublishFrame SimulationHost::publish(double nowSeconds)
{
    std::vector<galactic::RenderObject> current;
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
    for (const galactic::RenderObject &object : current) {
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

    for (const galactic::RenderObject &object : current) {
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
