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
    CyclePhaseChanged = 5,  // the cycle entered a new phase (#12); mass = new phase
    DustDepleted = 6,       // the finite dust budget is spent: formation ends (#12)
    EndgameReached = 7,     // dust gone and black holes dominate: collapse begins (#12)
    BigBang = 8,            // a fresh dust-filled universe began (#13)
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
