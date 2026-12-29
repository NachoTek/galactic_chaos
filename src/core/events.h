// Simulation events emitted by World::step().
#pragma once

#include <cstdint>

namespace galactic {

enum class EventKind : std::uint8_t {
    TickAdvanced = 0,       // no longer emitted: World::tick() is the record of time
    StarSupernova = 1,      // a massive star reached the end of its life
    StarFormed = 2,         // dust-gated star formation produced a new star
    SupernovaDustCloud = 3, // diffuse remnant emitted by a supernova (mass = ejecta)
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
    EndgameReached = 14,    // dust gone (or safety horizon): collapse begins (#12)
    BigBang = 15,           // a fresh dust-filled universe began (#13)
    // --- Added this wave (#27). The 0-15 block above is frozen; every new
    // kind starts at 16 so an existing numeric mapping can never be reused.
    GalaxyFormed = 16,      // a nebula condensed into a new galaxy (#27)
    StarMerged = 17,        // two massive stars merged and collapsed (#27)
    StarCaptured = 18,      // a star settled into a different surviving galaxy
    // --- Added with local black-hole physics (#75). The 0-18 block above
    // stays frozen; every later kind keeps its assigned number.
    DenseCoreConsumed = 19, // a dense core crossed a black hole horizon (#79)
    DustCaptured = 20,      // a horizon took part of a Nebula's dust (#79)
    BlackHoleMerged = 21,   // two existing black holes coalesced on horizon contact (#80)
    // --- Tidal stripping and debris (#81). ------------------------------
    TidalStripped = 22,     // outer material became debris (source id)
    TidalDisrupted = 23,    // tides destroyed the source outside the horizon
    DebrisCaptured = 24,    // debris crossed a horizon and fed the hole
    DebrisEscaped = 25,     // debris left the World or faded out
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

// Stable, human-readable name for an EventKind (used by logs and timelines).
// Routine individual Star lifecycle events. A World's recording policy may
// omit these at the append site; simulation, statistics and orbits are never
// affected.
inline bool isRoutineStarEventKind(EventKind kind)
{
    switch (kind) {
    case EventKind::StarFormed:
    case EventKind::StarCaptured:
    case EventKind::StarFlung:
    case EventKind::StarConsumed:
        return true;
    default:
        return false;
    }
}

inline const char *eventKindName(EventKind kind)
{
    switch (kind) {
    case EventKind::TickAdvanced:
        return "tick-advanced";
    case EventKind::StarSupernova:
        return "star-supernova";
    case EventKind::StarFormed:
        return "star-formed";
    case EventKind::SupernovaDustCloud:
        return "supernova-dust-cloud";
    case EventKind::NebulaDepleted:
        return "nebula-depleted";
    case EventKind::BlackHoleFormed:
        return "black-hole-formed";
    case EventKind::StarConsumed:
        return "star-consumed";
    case EventKind::GalaxyConsumed:
        return "galaxy-consumed";
    case EventKind::BlackHoleDissipated:
        return "black-hole-dissipated";
    case EventKind::GalaxyCollision:
        return "galaxy-collision";
    case EventKind::GalaxyMerged:
        return "galaxy-merged";
    case EventKind::StarFlung:
        return "star-flung";
    case EventKind::CyclePhaseChanged:
        return "cycle-phase-changed";
    case EventKind::DustDepleted:
        return "dust-depleted";
    case EventKind::EndgameReached:
        return "endgame-reached";
    case EventKind::BigBang:
        return "big-bang";
    case EventKind::GalaxyFormed:
        return "galaxy-formed";
    case EventKind::StarMerged:
        return "star-merged";
    case EventKind::StarCaptured:
        return "star-captured";
    case EventKind::DenseCoreConsumed:
        return "dense-core-consumed";
    case EventKind::DustCaptured:
        return "dust-captured";
    case EventKind::BlackHoleMerged:
        return "black-hole-merged";
    case EventKind::TidalStripped:
        return "tidal-stripped";
    case EventKind::TidalDisrupted:
        return "tidal-disrupted";
    case EventKind::DebrisCaptured:
        return "debris-captured";
    case EventKind::DebrisEscaped:
        return "debris-escaped";
    }
    return "unknown";
}

} // namespace galactic
