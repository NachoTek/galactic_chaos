#include "worldservice/simhost.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gc {

namespace {

bool sameState(const galactic::RenderObject &a, const galactic::RenderObject &b)
{
    return a.kind == b.kind && a.x == b.x && a.y == b.y && a.radius == b.radius
        && a.brightness == b.brightness && a.red == b.red && a.green == b.green
        && a.blue == b.blue && a.diffuseRadius == b.diffuseRadius
        && a.diffuseColor == b.diffuseColor && a.textured == b.textured
        && a.galaxyLight == b.galaxyLight;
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
    if (object.diffuseRadius > 0.0) {
        map.insert(QStringLiteral("diffuseRadius"), object.diffuseRadius);
        map.insert(QStringLiteral("diffuseR"), object.diffuseColor[0]);
        map.insert(QStringLiteral("diffuseG"), object.diffuseColor[1]);
        map.insert(QStringLiteral("diffuseB"), object.diffuseColor[2]);
    }
    if (object.textured) {
        map.insert(QStringLiteral("textured"), true);
    }
    if (object.galaxyLight) {
        const galactic::GalaxyLight &light = *object.galaxyLight;
        map.insert(QStringLiteral("lightProfile"), int(light.morphology));
        map.insert(QStringLiteral("lightRadius"), light.radius);
        map.insert(QStringLiteral("lightOpacity"), light.opacity);
        map.insert(QStringLiteral("lightOrientation"), light.orientation);
        map.insert(QStringLiteral("lightAxisRatio"), light.axisRatio);
        map.insert(QStringLiteral("lightSpin"), light.spin);
    }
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
    : SimulationHost(galactic::World::generate(topology.worldGeometry(), seed, config))
{
}

SimulationHost::SimulationHost(galactic::World world)
    : world_(std::move(world))
{
}

void SimulationHost::advanceTo(double elapsedSeconds, double maxBacklogSeconds,
                               std::uint64_t stopTick)
{
    // Real time is scaled by the debug multiplier into simulated time; the
    // fixed logical timestep itself is never scaled (#11).
    double realDelta = elapsedSeconds - realClockSeconds_;
    realClockSeconds_ = elapsedSeconds;
    if (world_.tick() >= stopTick || !(realDelta > 0.0) || !std::isfinite(realDelta)) {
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
    while (world_.tick() < stopTick && steppedTo_ + step <= target && guard++ < guardLimit) {
        world_.step();
        steppedTo_ += step;
    }
    if (world_.tick() == stopTick)
        simulatedClockSeconds_ = steppedTo_;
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
    auto frame = galactic::buildViewModel(world_);
    out.clear();
    out.reserve(frame.objects.size() + frame.clouds.size());

    // The shared projection groups each Galaxy's central mass and Stars in
    // objects, and its live remnants in clouds. Interleave the groups for
    // World1's documented order, then append the roaming holes and Nebulae.
    auto object = frame.objects.begin();
    auto cloud = frame.clouds.begin();
    for (const auto &galaxy : world_.galaxies()) {
        const auto end = object + 1 + galaxy.stars.size();
        out.insert(out.end(), std::make_move_iterator(object), std::make_move_iterator(end));
        object = end;
        for (const auto &remnant : galaxy.remnants) {
            if (remnant.alive())
                out.push_back(std::move(*cloud++));
        }
    }
    out.insert(out.end(), std::make_move_iterator(object), std::make_move_iterator(frame.objects.end()));
    out.insert(out.end(), std::make_move_iterator(cloud), std::make_move_iterator(frame.clouds.end()));
}

PublishFrame SimulationHost::publish(double nowSeconds)
{
    auto frame = encode(capture());
    commit(frame, nowSeconds);
    return frame;
}

PublishInput SimulationHost::capture() const
{
    PublishInput input{world_.tick(), static_cast<qulonglong>(world_.elapsedSeconds() * 1.0e6), {}};
    collect(input.objects);
    return input;
}

PublishFrame SimulationHost::encode(PublishInput input)
{
    const auto &current = input.objects;
    PublishFrame frame;
    frame.tick = input.tick;
    frame.elapsedUsec = input.elapsedUsec;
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
        QVariantMap map = objectToMap(object);
        if (it == lastPublished_.end() || !sameState(it->second, object))
            frame.changed.push_back(map);
        lastPublished_[object.id] = object;
        frame.all.push_back(std::move(map));
    }

    return frame;
}

void SimulationHost::commit(const PublishFrame &frame, double nowSeconds)
{
    publishedObjects_ = frame.all;
    publishedTick_ = frame.tick;
    publishedElapsedUsec_ = frame.elapsedUsec;
    ++revision_;
    lastPublishSeconds_ = nowSeconds;
}

} // namespace gc
