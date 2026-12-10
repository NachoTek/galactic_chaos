// Simulation events emitted by World::step().
#pragma once

#include <cstdint>

namespace galactic {

enum class EventKind : std::uint8_t {
    TickAdvanced = 0,       // one fixed timestep completed
    StarSupernova = 1,      // a massive star reached the end of its life
    StarFormed = 2,         // dust-gated star formation produced a new star
    SupernovaDustCloud = 3, // visual dust cloud emitted by a supernova
    NebulaDepleted = 4,     // a nebula's dust reservoir reached zero
    BlackHoleFormed = 5,    // a massive star or a central mass collapsed
    StarConsumed = 6,       // a black hole captured and absorbed a star
    GalaxyConsumed = 7,     // a black hole swallowed a whole galaxy
    BlackHoleDissipated = 8, // an unfed black hole shrank away
    GalaxyCollision = 9,    // two galaxies entered each other's encounter zone
    GalaxyMerged = 10,      // two central masses merged into one galaxy
    StarFlung = 11,         // an encounter unbound a star from its swarm
    CyclePhaseChanged = 12, // the cycle entered a new phase (#12); mass = new phase
    DustDepleted = 13,      // the finite dust budget is spent: formation ends (#12)
    EndgameReached = 14,    // dust gone and black holes dominate: collapse begins (#12)
    BigBang = 15,           // a fresh dust-filled universe began (#13)
};

struct Event {
    EventKind kind = EventKind::TickAdvanced;
    std::uint64_t tick = 0;
    std::uint64_t objectId = 0; // galaxy/star/nebula id the event concerns, if any
    // World-space location and physical detail, used by the visual adapter.
    double x = 0.0;
    double y = 0.0;
    double mass = 0.0;
    double radius = 0.0;
};

} // namespace galactic
