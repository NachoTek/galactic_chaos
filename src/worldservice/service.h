// Galactic Chaos session-bus WorldService object.
//
// Split out of main.cpp so the deferral/topology behaviour can be exercised by
// an adapter-level test without a session bus (tests/worldservice_topology_defer.cpp).
//
// Activated path (bus activation, no argv/env): a service constructed without a
// topology has NO World. It waits (bounded, see main.cpp) for the first client
// to call SetTopology(), then generates the World from exactly that output set.
// There is deliberately no hardcoded default in this path.
#pragma once

#include "core/topology.h"
#include "core/world.h"

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>

namespace gc {
class SimulationHost;
struct PublishFrame;
} // namespace gc

class QElapsedTimer;
class QTimer;

class WorldService final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.nachotek.GalacticChaos.World1")
    Q_PROPERTY(qulonglong tick READ tick)
    Q_PROPERTY(qulonglong elapsedUsec READ elapsedUsec)
    Q_PROPERTY(double speed READ speed)
    // True once a World exists (explicit constructor topology or SetTopology).
    Q_PROPERTY(bool topologyConfigured READ topologyConfigured NOTIFY topologyConfiguredChanged)

public:
    // Explicit topology (CLI/env/--default-topology or a deterministic test):
    // generates the World immediately.
    WorldService(const galactic::Topology &topology, std::uint64_t seed,
                 double publishIntervalSeconds, std::size_t logLimit,
                 double speed = 1.0, const galactic::WorldConfig &config = {},
                 QObject *parent = nullptr);

    // Deferred: no World until SetTopology() is called by a client.
    WorldService(std::uint64_t seed, double publishIntervalSeconds, std::size_t logLimit,
                 double speed = 1.0, const galactic::WorldConfig &config = {},
                 QObject *parent = nullptr);

    ~WorldService() override;

    qulonglong tick() const;
    qulonglong elapsedUsec() const;
    double speed() const;
    bool topologyConfigured() const { return m_ready; }

    // One published tick retained in the bounded change log.
    struct DeltaEntry {
        qulonglong tick = 0;
        qulonglong elapsedUsec = 0;
        QVariantList changes;
    };

public Q_SLOTS:
    // Additive v1.1 method: the first client supplies the real output set as
    // the same array of {id,x,y,w,h,dpr} dicts Snapshot() reports in `views`.
    // Accepted only while no World exists; a second call (or a service started
    // with an explicit topology) returns false and changes nothing.
    bool SetTopology(QVariantList outputs);

    // Runtime debug speed (#11). Additive method on the frozen v1 interface:
    // clients that never call it are unaffected and run at 1x. Before a World
    // exists the value is retained and applied at generation time.
    bool SetSpeed(double speed);

    QVariantMap Snapshot();
    QVariantMap QueryDelta(qulonglong since);

Q_SIGNALS:
    void Delta(qulonglong tick, qulonglong elapsedUsec, QVariantList changes);
    void topologyConfiguredChanged(bool configured);

private Q_SLOTS:
    void onTick();

private:
    void init();
    void generate(const galactic::Topology &topology);
    void record(const gc::PublishFrame &frame);

    std::unique_ptr<gc::SimulationHost> m_sim;
    galactic::Topology m_topology;
    QVariantList m_views;
    std::unique_ptr<QElapsedTimer> m_clock;
    std::unique_ptr<QTimer> m_timer;
    std::uint64_t m_seed = 0;
    double m_publishInterval = 1.0 / 30.0;
    std::size_t m_logLimit = 600;
    double m_speed = 1.0;
    galactic::WorldConfig m_config;
    bool m_ready = false;
    std::deque<DeltaEntry> m_log;
};
