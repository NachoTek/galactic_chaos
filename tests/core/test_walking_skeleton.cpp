// Ticket #2: walking skeleton — deterministic headless run, events, and the
// render adapter seam exercised with a fake renderer.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <cmath>
#include <set>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

// A fake renderer: consumes RenderFrames exactly like a real Qt Quick renderer
// would, but only records them. This proves the adapter seam without Qt.
class FakeRenderer {
public:
    void submit(const RenderFrame &frame) { frames_.push_back(frame); }
    const std::vector<RenderFrame> &frames() const { return frames_; }
    std::size_t frameCount() const { return frames_.size(); }

private:
    std::vector<RenderFrame> frames_;
};

} // namespace

int main()
{
    const Topology topology = oneDisplay();
    const WorldConfig config;

    // A headless client supplies the World size without a display topology.
    const auto geometry = WorldGeometry::rectangle(1920.0, 1080.0);
    World world = World::generate(geometry, 42, config);
    const World displayWorld = World::generate(topology, 42, config);
    CHECK(world.stateDigest() == displayWorld.stateDigest());
    CHECK_NEAR(world.initialDust(), displayWorld.initialDust(), 1e-9);
    const RenderFrame initialFrame = buildViewModel(world);
    CHECK_NEAR(initialFrame.worldBounds.width(), 1920.0, 1e-9);
    CHECK_NEAR(initialFrame.worldBounds.height(), 1080.0, 1e-9);
    CHECK(World::generate(WorldGeometry::rectangle(-1.0, 1080.0), 42).galaxies().empty());
    CHECK(world.seed() == 42);
    CHECK(world.galaxies().size() > 0);
    CHECK(world.starCount() == world.sizing().expectedStars);
    CHECK(world.starCount() > 0);
    CHECK(world.tick() == 0);

    // Fixed-timestep run advances state. A step is recorded on the tick
    // counter, never as an event of its own.
    const std::uint64_t beforeTick = world.tick();
    for (int i = 0; i < 240; ++i) {
        world.step();
    }
    // One tick per step, on the counter.
    CHECK(world.tick() == beforeTick + 240);
    CHECK_NEAR(world.elapsedSeconds(), 240.0 * kFixedTimestepSeconds, 1e-9);
    // The log holds no tick events.
    std::size_t tickEvents = 0;
    for (const Event &e : world.events()) {
        if (e.kind == EventKind::TickAdvanced) {
            ++tickEvents;
        }
    }
    CHECK(tickEvents == 0);

    // The event log is bounded. A World that appends several times the log's
    // capacity keeps only the newest events, with nobody draining the log.
    {
        // Any remaining dust counts as spent and the collapse is one step long,
        // so every step ends the cycle and restarts the universe: each step
        // appends its cycle events and a BigBang.
        WorldConfig restarting = config;
        restarting.cycle.endgameDustFraction = 1.0;
        restarting.cycle.collapseDurationSeconds = kFixedTimestepSeconds;
        World busy = World::generate(geometry, 42, restarting);
        // Read the log through a cursor the whole way, as the cycle tests do.
        std::vector<Event> read;
        World::EventCursor cursor = busy.eventCursor();
        const World::EventCursor severalLogs = 4 * kMaxEventLogEntries;
        for (int i = 0; i < 100000 && busy.eventCursor() < severalLogs; ++i) {
            busy.step();
            for (const Event &event : busy.eventsSince(cursor)) {
                read.push_back(event);
            }
            cursor = busy.eventCursor();
        }
        CHECK(busy.eventCursor() >= severalLogs); // the run really overflowed the log
        CHECK(busy.events().size() <= kMaxEventLogEntries);
        CHECK(!busy.events().empty() && busy.events().back().kind == EventKind::BigBang); // the newest stayed
        CHECK(read.size() == busy.eventCursor()); // the cursor lost nothing across the wraps
        CHECK(busy.cycle().cycleIndex() > 0);
        const RenderFrame restartedFrame = buildViewModel(busy);
        CHECK_NEAR(restartedFrame.worldBounds.width(), initialFrame.worldBounds.width(), 1e-9);
        CHECK_NEAR(restartedFrame.worldBounds.height(), initialFrame.worldBounds.height(), 1e-9);
    }

    // Determinism: same seed and same steps => identical state and events.
    World a = World::generate(topology, 1234, config);
    World b = World::generate(topology, 1234, config);
    CHECK(a.stateDigest() == b.stateDigest());
    a.clearEvents();
    b.clearEvents();
    for (int i = 0; i < 500; ++i) {
        a.step();
        b.step();
    }
    CHECK(a.stateDigest() == b.stateDigest());
    CHECK(a.tick() == b.tick());
    CHECK(a.events().size() == b.events().size());
    bool eventsMatch = a.events().size() == b.events().size();
    for (std::size_t i = 0; eventsMatch && i < a.events().size(); ++i) {
        eventsMatch = a.events()[i].kind == b.events()[i].kind && a.events()[i].tick == b.events()[i].tick
            && a.events()[i].objectId == b.events()[i].objectId;
    }
    CHECK(eventsMatch);

    // A different seed produces a different World.
    World other = World::generate(topology, 9999, config);
    CHECK(other.stateDigest() != a.stateDigest() || other.stateDigest() != b.stateDigest());

    // The adapter maps core state to a render-ready view model. It is
    // unclipped: one frame holds every star and central mass of the World,
    // and what a view draws is the renderer's clip rule (`worldservice-seam`).
    const RenderFrame whole = buildViewModel(world);
    CHECK(whole.tick == world.tick());
    CHECK_NEAR(whole.elapsedSeconds, world.elapsedSeconds(), 1e-12);
    CHECK(whole.objects.size()
          == world.starCount() + world.centralMassCount() + world.blackHoleCount()
                 + world.debrisCount());
    for (const RenderObject &o : whole.objects) {
        CHECK(std::isfinite(o.x) && std::isfinite(o.y));
        CHECK(o.radius > 0.0);
        CHECK(o.brightness > 0.0 && o.brightness <= 1.0);
    }
    std::size_t centralMasses = 0;
    std::size_t renderedHoles = 0;
    for (const RenderObject &o : whole.objects) {
        if (o.kind == RenderKind::CentralMass) {
            ++centralMasses;
        } else if (o.kind == RenderKind::BlackHole) {
            ++renderedHoles;
        }
    }
    // A seeded central black hole renders as a BlackHole, not a dense core.
    CHECK(centralMasses + renderedHoles == world.centralMassCount() + world.blackHoleCount());

    // The fake renderer consumes frames; the tick advances between frames.
    FakeRenderer renderer;
    renderer.submit(buildViewModel(world));
    world.step();
    renderer.submit(buildViewModel(world));
    CHECK(renderer.frameCount() == 2);
    CHECK(renderer.frames()[1].tick == renderer.frames()[0].tick + 1);

    return gctest::report("core-walking-skeleton");
}
