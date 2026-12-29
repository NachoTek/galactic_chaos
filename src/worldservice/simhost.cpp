#include "worldservice/simhost.h"

#include <QLoggingCategory>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

Q_LOGGING_CATEGORY(advanceTrace, "galacticchaos.pacing.advance", QtWarningMsg)

namespace gc {

namespace {

qint64 monotonicNowNs()
{
#ifdef Q_OS_LINUX
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return static_cast<qint64>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
#endif
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

qint64 threadCpuNowNs()
{
#ifdef Q_OS_LINUX
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return static_cast<qint64>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
#endif
    return 0;
}

bool sameState(const galactic::RenderObject &a, const galactic::RenderObject &b)
{
    return a.kind == b.kind && a.x == b.x && a.y == b.y && a.radius == b.radius
        && a.brightness == b.brightness && a.red == b.red && a.green == b.green
        && a.blue == b.blue && a.diffuseRadius == b.diffuseRadius
        && a.diffuseColor == b.diffuseColor && a.textured == b.textured
        && a.nebulaType == b.nebulaType && a.nebulaSeed == b.nebulaSeed
        && a.nebulaRotation == b.nebulaRotation
        && a.galaxyLight == b.galaxyLight && a.stretch == b.stretch
        && a.narrow == b.narrow && a.stretchAngle == b.stretchAngle
        && (a.supernovaLight == b.supernovaLight
            || (a.supernovaLight && b.supernovaLight && *a.supernovaLight == *b.supernovaLight));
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
    case galactic::RenderKind::Debris:
        return "debris";
    case galactic::RenderKind::ShockFront:
        return "shock-front";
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
    if (object.kind == galactic::RenderKind::Nebula) {
        map.insert(QStringLiteral("nebulaType"), object.nebulaType);
        map.insert(QStringLiteral("nebulaSeed"),
                   QString::number(static_cast<qulonglong>(object.nebulaSeed)));
        map.insert(QStringLiteral("nebulaRotation"), object.nebulaRotation);
    }
    if (object.supernovaLight) {
        const auto &light = *object.supernovaLight;
        map.insert(QStringLiteral("ejectaSeed"), QString::number(light.seed));
        map.insert(QStringLiteral("flash"), light.flash);
        QVariantList litSectors;
        for (double value : light.litSectors)
            litSectors.append(value);
        map.insert(QStringLiteral("litSectors"), litSectors);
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
    if (galactic::hasVisibleTidalDeformation(object)) {
        map.insert(QStringLiteral("stretch"), object.stretch);
        map.insert(QStringLiteral("narrow"), object.narrow);
        map.insert(QStringLiteral("stretchAngle"), object.stretchAngle);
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
    // Instrumentation is off unless the debug category is enabled; the
    // timestamps share Linux CLOCK_MONOTONIC with the monitor/windows, and
    // thread CPU is CLOCK_THREAD_CPUTIME_ID for this (simulation) thread.
    const bool trace = advanceTrace().isDebugEnabled();
    qint64 traceMonoStart = 0;
    qint64 traceCpuStart = 0;
    std::uint64_t traceStartTick = 0;
    if (trace) {
        traceMonoStart = monotonicNowNs();
        traceCpuStart = threadCpuNowNs();
        traceStartTick = world_.tick();
    }
    std::uint64_t discardedUs = 0;
    auto finishTrace = [&]() {
        if (!trace)
            return;
        const auto stepsTaken = world_.tick() - traceStartTick;
        const qint64 monoEnd = monotonicNowNs();
        const qint64 cpuEnd = threadCpuNowNs();
        const std::uint64_t callWallNs =
            monoEnd >= traceMonoStart ? static_cast<std::uint64_t>(monoEnd - traceMonoStart) : 0;
        const std::uint64_t callCpuNs =
            cpuEnd >= traceCpuStart ? static_cast<std::uint64_t>(cpuEnd - traceCpuStart) : 0;
        traceStepsTotal_ += stepsTaken;
        traceDiscardedUsTotal_ += discardedUs;
        traceCpuNsTotal_ += callCpuNs;
        qCDebug(advanceTrace)
            << qulonglong(monoEnd) << qulonglong(traceCpuNsTotal_)
            << qulonglong(traceStepsTotal_) << qulonglong(traceDiscardedUsTotal_)
            << qulonglong(world_.tick())
            << qulonglong(static_cast<std::uint64_t>(world_.elapsedSeconds() * 1.0e6))
            << speedControl_.speed() << qulonglong(callCpuNs)
            << qulonglong(callWallNs) << qulonglong(stepsTaken)
            << qulonglong(discardedUs);
    };

    // Real time is scaled by the debug multiplier into simulated time; the
    // fixed logical timestep itself is never scaled (#11).
    double realDelta = elapsedSeconds - realClockSeconds_;
    realClockSeconds_ = elapsedSeconds;
    if (world_.tick() >= stopTick || !(realDelta > 0.0) || !std::isfinite(realDelta)) {
        finishTrace();
        return;
    }
    simulatedClockSeconds_ += realDelta * speedControl_.speed();
    const double target = simulatedClockSeconds_;
    if (target <= steppedTo_ + galactic::kFixedTimestepSeconds) {
        finishTrace();
        return;
    }
    // Bound catch-up: after a stall, resume from at most maxBacklog behind
    // rather than replaying the whole gap.
    if (target - steppedTo_ > maxBacklogSeconds) {
        if (trace) {
            const double droppedUs = (target - steppedTo_ - maxBacklogSeconds) * 1.0e6;
            const auto remaining = std::numeric_limits<std::uint64_t>::max() - traceDiscardedUsTotal_;
            discardedUs = droppedUs + 0.5 < static_cast<double>(remaining)
                ? static_cast<std::uint64_t>(droppedUs + 0.5)
                : remaining;
        }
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
    finishTrace();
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
        const bool centralPresent = galaxy.central.type != galactic::CentralMassType::Consumed
            && galaxy.central.mass > 0.0;
        const auto end = object + (centralPresent ? 1 : 0) + galaxy.stars.size();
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
        const bool wasDeformed = it != lastPublished_.end()
            && galactic::hasVisibleTidalDeformation(it->second);
        const bool isDeformed = galactic::hasVisibleTidalDeformation(object);
        QVariantMap canonical = objectToMap(object);
        if (it == lastPublished_.end() || !sameState(it->second, object)) {
            QVariantMap delta = canonical;
            // Deltas are merged into the client's previous map. When a body
            // returns to round, publish explicit defaults so stale shape keys
            // are cleared over the wire (#82). Only the delta carries these;
            // the authoritative snapshot stays canonical so it matches the
            // Viewer projection at the same tick.
            if (wasDeformed && !isDeformed) {
                delta.insert(QStringLiteral("stretch"), 1.0);
                delta.insert(QStringLiteral("narrow"), 1.0);
                delta.insert(QStringLiteral("stretchAngle"), 0.0);
            }
            frame.changed.push_back(std::move(delta));
        }
        lastPublished_[object.id] = object;
        frame.all.push_back(std::move(canonical));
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
