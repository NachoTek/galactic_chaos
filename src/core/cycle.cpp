#include "core/cycle.h"

#include "core/world.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace galactic {

namespace {

constexpr std::uint64_t kSeedMix = 0x9e3779b97f4a7c15ULL;

std::uint64_t splitMix64(std::uint64_t x)
{
    x += kSeedMix;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

} // namespace

const char *cyclePhaseName(CyclePhase phase)
{
    switch (phase) {
    case CyclePhase::DustFilled:
        return "dust-filled";
    case CyclePhase::Formation:
        return "formation";
    case CyclePhase::Depletion:
        return "depletion";
    case CyclePhase::BlackHoleDominance:
        return "black-hole-dominance";
    case CyclePhase::Collapse:
        return "collapse";
    }
    return "unknown";
}

std::uint64_t deriveCycleSeed(std::uint64_t baseSeed, std::uint64_t cycleIndex)
{
    if (cycleIndex == 0) {
        return baseSeed;
    }
    std::uint64_t next = splitMix64(baseSeed ^ (cycleIndex * kSeedMix));
    if (next == baseSeed) {
        // Astronomically unlikely, but never reuse the previous universe's
        // seed: the whole point of a restart is a fresh universe.
        next = splitMix64(next + cycleIndex);
    }
    return next;
}

Cycle::Cycle(const CycleConfig &config) : config_(config)
{
    if (!(config_.cycleDurationSeconds > 0.0) || !std::isfinite(config_.cycleDurationSeconds)) {
        config_.cycleDurationSeconds = 3600.0;
    }
    if (!(config_.collapseDurationSeconds > 0.0) || !std::isfinite(config_.collapseDurationSeconds)) {
        config_.collapseDurationSeconds = 45.0;
    }
}

CyclePhase Cycle::timedPhase() const
{
    const double d = config_.cycleDurationSeconds;
    if (elapsedInCycle_ < config_.formationStartFraction * d) {
        return CyclePhase::DustFilled;
    }
    if (elapsedInCycle_ < config_.depletionStartFraction * d) {
        return CyclePhase::Formation;
    }
    if (elapsedInCycle_ < config_.blackHoleStartFraction * d) {
        return CyclePhase::Depletion;
    }
    return CyclePhase::BlackHoleDominance;
}

void Cycle::emit(World &world, EventKind kind, double x, double y, double mass, double radius) const
{
    Event event;
    event.kind = kind;
    event.tick = world.tick();
    event.objectId = cycleIndex_;
    event.x = x;
    event.y = y;
    event.mass = mass;
    event.radius = radius;
    world.events().push_back(event);
}

void Cycle::enterPhase(CyclePhase phase, World &world)
{
    if (phase_ == phase) {
        return;
    }
    phase_ = phase;
    // Phase changes carry the new phase in mass and the cycle time in radius.
    emit(world, EventKind::CyclePhaseChanged, 0.0, 0.0, static_cast<double>(phase), elapsedInCycle_);
}

CycleStatus Cycle::status(const World &world) const
{
    CycleStatus status;
    status.phase = phase_;
    status.cycleIndex = cycleIndex_;
    status.elapsedInCycle = elapsedInCycle_;
    status.elapsedTotal = elapsedTotal_;
    status.cycleDuration = config_.cycleDurationSeconds;
    status.galaxyCount = world.galaxies().size();
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type == CentralMassType::BlackHole) {
            ++status.blackHoleCount;
        }
    }
    const double initialDust = world.initialDust();
    if (initialDust > 0.0) {
        status.dustFraction = std::clamp(world.dustRemaining() / initialDust, 0.0, 1.0);
    }
    status.dustDepleted = initialDust <= 0.0
        || world.dustRemaining() <= config_.endgameDustFraction * initialDust;
    const double required = std::ceil(config_.blackHoleDominanceFraction
                                      * static_cast<double>(status.galaxyCount));
    status.blackHolesDominate = status.blackHoleCount > 0
        && static_cast<double>(status.blackHoleCount) >= required;
    status.endgame = endgameReached_;
    status.stalled = config_.endgameSafetyHorizonSeconds > 0.0
        && elapsedInCycle_ >= config_.endgameSafetyHorizonSeconds
        && !status.dustDepleted;
    return status;
}

bool Cycle::advance(double dtSeconds, World &world)
{
    if (!(dtSeconds > 0.0) || !std::isfinite(dtSeconds)) {
        return false;
    }

    // Cycle bookkeeping continues while collapsing so the phase event stream
    // and cycle time stay monotone.
    elapsedTotal_ += dtSeconds;

    if (!collapseStarted_) {
        elapsedInCycle_ += dtSeconds;

        const CycleStatus status = this->status(world);

        // Dust depletion is a cycle signal: star formation is already
        // dust-gated by #6, so once the reservoir is spent the cycle says so.
        if (!dustDepletionReported_ && world.initialDust() > 0.0 && status.dustDepleted) {
            dustDepletionReported_ = true;
            emit(world, EventKind::DustDepleted, 0.0, 0.0, world.initialDust(),
                 elapsedInCycle_);
        }

        // Endgame is condition-triggered by the finite dust budget (#26). The
        // threshold is endgameDustFraction of the initial reservoir. Black-hole
        // dominance is a desired consequence, not a gate: it is reported in the
        // status but never required to end the cycle. The safety horizon is a
        // fallback for a World that cannot deplete its dust (e.g. formation
        // disabled); it is deliberately not the normal trigger.
        const bool dustCondition = world.initialDust() > 0.0 && status.dustDepleted;
        // The safety horizon is diagnostic only: crossing it above the dust
        // threshold sets CycleStatus::stalled and keeps the cycle running. It
        // must never start the collapse — DK ruled that the dust quantity is
        // the trigger (#26). A truly stuck World stays observable instead of
        // being given a fabricated ending.
        if (dustCondition) {
            endgameReached_ = true;
            collapseStarted_ = true;
            collapseElapsed_ = 0.0;
            enterPhase(CyclePhase::Collapse, world);
            emit(world, EventKind::EndgameReached, 0.0, 0.0, elapsedInCycle_,
                 static_cast<double>(status.blackHoleCount));
        } else {
            enterPhase(timedPhase(), world);
        }
    }

    if (collapseStarted_) {
        collapseElapsed_ += dtSeconds;
        collapseMatter(dtSeconds, world);
        if (collapseElapsed_ >= config_.collapseDurationSeconds) {
            return true;
        }
    }

    return false;
}

void Cycle::collapseMatter(double dtSeconds, World &world) const
{
    // Remainder matter falls toward the nearest black hole; with no black hole
    // yet, it falls toward each galaxy's own central mass.
    std::vector<Vec2> holes;
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type == CentralMassType::BlackHole) {
            holes.push_back(galaxy.central.position);
        }
    }

    const double pull = std::min(1.0, config_.collapsePullPerSecond * dtSeconds);
    if (pull <= 0.0) {
        return;
    }

    for (Galaxy &galaxy : world.galaxies()) {
        Vec2 target = galaxy.central.position;
        if (!holes.empty()) {
            double best = std::numeric_limits<double>::infinity();
            for (const Vec2 &hole : holes) {
                const double d = (hole - galaxy.center).lengthSquared();
                if (d < best) {
                    best = d;
                    target = hole;
                }
            }
        }
        for (Star &star : galaxy.stars) {
            star.position = star.position + (target - star.position) * pull;
        }
    }
}

void Cycle::beginCycle()
{
    ++cycleIndex_;
    phase_ = CyclePhase::DustFilled;
    elapsedInCycle_ = 0.0;
    collapseElapsed_ = 0.0;
    collapseStarted_ = false;
    endgameReached_ = false;
    dustDepletionReported_ = false;
}

} // namespace galactic
