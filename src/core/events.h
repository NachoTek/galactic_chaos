// Simulation events emitted by World::step().
#pragma once

#include <cstdint>

namespace galactic {

enum class EventKind : std::uint8_t {
    TickAdvanced = 0,   // one fixed timestep completed
    StarSupernova = 1,  // a massive star reached the end of its life
};

struct Event {
    EventKind kind = EventKind::TickAdvanced;
    std::uint64_t tick = 0;
    std::uint64_t objectId = 0; // galaxy/star id the event concerns, if any
};

} // namespace galactic
