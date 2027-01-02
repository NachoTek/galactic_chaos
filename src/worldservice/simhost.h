// Service-side adapter over the Qt-free simulation core (src/core, consumed
// as-is). Owns a galactic::World, advances it at the core's fixed timestep on a
// real clock, and decimates publication to a bounded rate. Only objects whose
// rendered state changed since the previous publish are emitted, so D-Bus
// traffic is coalesced instead of one message per 1/120 s physics tick.
//
// Lifecycle (#24): a publish also carries tombstones for objects that vanished
// since the previous publish (supernova, capture, dissipation, galaxy
// consumption, big bang). A tombstone is the object's `{id, kind}` dict plus
// `removed: true`; see docs/spec.md "Ticket #24".
#pragma once

#include "core/topology.h"
#include "core/speed.h"
#include "core/world.h"
#include "core/viewmodel.h"

#include <QVariantList>
#include <QVariantMap>

#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace gc {

// One published tick: the object states that changed since the previous
// publish, any removal tombstones, and the full current object set (for
// snapshots). `changed` holds tombstones first, then changed/added objects;
// it may carry a partial reset (e.g. tidal shape defaults) that `all` must
// omit so authoritative snapshots stay canonical.
struct PublishInput {
    std::uint64_t tick;
    qulonglong elapsedUsec;
    std::vector<galactic::RenderObject> objects;
};

struct PublishFrame {
    std::uint64_t tick = 0;
    qulonglong elapsedUsec = 0;
    QVariantList changed;
    QVariantList all;
};

// Wire name of a render kind: "star", "central", "nebula",
// "supernova-remnant", "blackhole", "debris".
const char *kindName(galactic::RenderKind kind);

// Renders a RenderObject to the v1 object dict: id + x + y (required) plus
// kind/radius/brightness/r/g/b extras the client may carry.
QVariantMap objectToMap(const galactic::RenderObject &object);

// A tombstone for an object that no longer exists. `kind` is the kind string
// it had, so a client can report what it dropped.
QVariantMap tombstonesToMap(std::uint64_t id, galactic::RenderKind kind);

class SimulationHost {
public:
    SimulationHost(const galactic::Topology &topology, std::uint64_t seed,
                   const galactic::WorldConfig &config = {});

    explicit SimulationHost(galactic::World world);

    // Advance the World with fixed steps until it reaches elapsedSeconds of
    // real (service) time scaled by the current speed multiplier. A bounded
    // backlog (default 0.25 s) is dropped rather than replaying a huge
    // catch-up burst after a stall.
    void advanceTo(double elapsedSeconds, double maxBacklogSeconds = 0.25,
                   std::uint64_t stopTick = std::numeric_limits<std::uint64_t>::max());

    // Runtime debug speed (#11): a pacing multiplier. The fixed logical
    // timestep never changes, so the same number of logical steps always
    // produces the same World state at any speed. Returns false and keeps the
    // previous value when the multiplier is invalid.
    bool setSpeed(double speed) { return speedControl_.setSpeed(speed); }
    double speed() const { return speedControl_.speed(); }

    // True when at least intervalSeconds of wall time has passed since the last
    // publish and the World has actually advanced a tick.
    bool publishDue(double nowSeconds, double intervalSeconds) const;

    // Build a publish frame: compare current object state against the last
    // published state, emit removal tombstones for objects that disappeared
    // and changed dicts for objects that appeared or changed. Records the new
    // baseline.
    PublishFrame publish(double nowSeconds);

    // Capture is on the World thread. Only one encoder may run at a time;
    // it owns the delta baseline until it returns. Commit is on the World thread.
    PublishInput capture() const;
    PublishFrame encode(PublishInput input);
    void commit(const PublishFrame &frame, double nowSeconds);

    void stepOnce() { world_.step(); }
    const galactic::World &world() const { return world_; }
    // Mutable access exists for deterministic tests that plant a body and for
    // the service's accepted live topology refresh (effective bounds/sizing
    // only, no reset); the service never otherwise mutates the World outside
    // World::step().
    galactic::World &world() { return world_; }

    std::uint64_t publishedTick() const { return publishedTick_; }
    qulonglong publishedElapsedUsec() const { return publishedElapsedUsec_; }
    std::uint32_t revision() const { return revision_; }
    const QVariantList &publishedObjects() const { return publishedObjects_; }

private:
    void collect(std::vector<galactic::RenderObject> &out) const;

    galactic::World world_;
    std::unordered_map<std::uint64_t, galactic::RenderObject> lastPublished_;
    QVariantList publishedObjects_;
    std::uint64_t publishedTick_ = 0;
    qulonglong publishedElapsedUsec_ = 0;
    std::uint32_t revision_ = 0;
    double lastPublishSeconds_ = -1.0e9;
    double steppedTo_ = 0.0;
    // Speed pacing (#11): real time is accumulated through the controller and
    // converted into fixed logical steps.
    galactic::SpeedControl speedControl_;
    double realClockSeconds_ = 0.0;
    double simulatedClockSeconds_ = 0.0;

    // Off-by-default pacing trace accumulators (galacticchaos.pacing.advance).
    // They are only updated inside advanceTo() when that debug category is
    // enabled; production pacing is untouched.
    std::uint64_t traceCpuNsTotal_ = 0;
    std::uint64_t traceStepsTotal_ = 0;
    std::uint64_t traceDiscardedUsTotal_ = 0;
};

} // namespace gc
