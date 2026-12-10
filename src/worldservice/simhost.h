// Service-side adapter over the Qt-free simulation core (src/core, consumed
// as-is). Owns a galactic::World, advances it at the core's fixed timestep on a
// real clock, and decimates publication to a bounded rate. Only objects whose
// rendered state changed since the previous publish are emitted, so D-Bus
// traffic is coalesced instead of one message per 1/120 s physics tick.
#pragma once

#include "core/topology.h"
#include "core/world.h"

#include <QVariantList>
#include <QVariantMap>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace gc {

// A rendered body in signed logical World coordinates, matching the core's
// RenderObject semantics (see src/core/viewmodel.h) so the service publishes
// exactly what the render seam would produce.
struct ObjectState {
    std::uint64_t id = 0;
    int kind = 0; // 0 = star, 1 = central mass
    double x = 0.0;
    double y = 0.0;
    double radius = 0.0;
    double brightness = 0.0;
};

// One published tick: the objects that changed since the previous publish plus
// the full current object set (for snapshots).
struct PublishFrame {
    std::uint64_t tick = 0;
    qulonglong elapsedUsec = 0;
    QVariantList changed;
    QVariantList all;
};

// Renders an object to the frozen v1 object dict: id + x + y (required) plus
// kind/radius/brightness extras the client may carry.
QVariantMap objectToMap(const ObjectState &object);

class SimulationHost {
public:
    SimulationHost(const galactic::Topology &topology, std::uint64_t seed,
                   const galactic::WorldConfig &config = {});

    // Advance the World with fixed steps until it reaches elapsedSeconds of
    // simulated time. A bounded backlog (default 0.25 s) is dropped rather than
    // replaying a huge catch-up burst after a stall.
    void advanceTo(double elapsedSeconds, double maxBacklogSeconds = 0.25);

    // True when at least intervalSeconds of wall time has passed since the last
    // publish and the World has actually advanced a tick.
    bool publishDue(double nowSeconds, double intervalSeconds) const;

    // Build a publish frame: compare current object state against the last
    // published state and emit only changed objects. Records the new baseline.
    PublishFrame publish(double nowSeconds);

    void stepOnce() { world_.step(); }
    const galactic::World &world() const { return world_; }
    // Mutable access exists for deterministic tests that plant a body; the
    // service itself never mutates the World outside World::step().
    galactic::World &world() { return world_; }

    std::uint64_t publishedTick() const { return publishedTick_; }
    qulonglong publishedElapsedUsec() const { return publishedElapsedUsec_; }
    std::uint32_t revision() const { return revision_; }
    const QVariantList &publishedObjects() const { return publishedObjects_; }

private:
    void collect(std::vector<ObjectState> &out) const;

    galactic::World world_;
    std::unordered_map<std::uint64_t, ObjectState> lastPublished_;
    QVariantList publishedObjects_;
    std::uint64_t publishedTick_ = 0;
    qulonglong publishedElapsedUsec_ = 0;
    std::uint32_t revision_ = 0;
    double lastPublishSeconds_ = -1.0e9;
    double steppedTo_ = 0.0;
};

} // namespace gc
