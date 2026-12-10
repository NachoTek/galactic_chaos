#include "worldservice/simhost.h"

#include <algorithm>
#include <cmath>

namespace gc {

namespace {

// Same render mapping as src/core/viewmodel.cpp (kept service-side so the core
// stays untouched and single-owner in its own ticket).
ObjectState toState(const galactic::Star &star)
{
    ObjectState state;
    state.id = star.id;
    state.kind = 0;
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
    state.kind = 1;
    state.x = central.position.x;
    state.y = central.position.y;
    state.radius = 1.5 + std::log10(std::max(central.mass, 1.0)) * 0.6;
    state.brightness = 1.0;
    return state;
}

bool sameState(const ObjectState &a, const ObjectState &b)
{
    return a.kind == b.kind && a.x == b.x && a.y == b.y && a.radius == b.radius
        && a.brightness == b.brightness;
}

} // namespace

QVariantMap objectToMap(const ObjectState &object)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::number(object.id));
    map.insert(QStringLiteral("kind"),
               object.kind == 1 ? QStringLiteral("central") : QStringLiteral("star"));
    map.insert(QStringLiteral("x"), object.x);
    map.insert(QStringLiteral("y"), object.y);
    map.insert(QStringLiteral("radius"), object.radius);
    map.insert(QStringLiteral("brightness"), object.brightness);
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
    std::uint64_t count = 0;
    for (const galactic::Galaxy &galaxy : world_.galaxies()) {
        count += galaxy.stars.size() + 1;
    }
    out.reserve(static_cast<std::size_t>(count));
    for (const galactic::Galaxy &galaxy : world_.galaxies()) {
        out.push_back(toState(galaxy.central));
        for (const galactic::Star &star : galaxy.stars) {
            out.push_back(toState(star));
        }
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
