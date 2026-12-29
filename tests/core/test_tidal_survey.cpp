// Ticket #81: seeded Survey replay at representative density.
//
// The scenario below is the replay reference for Viewer and installed Survey
// parity: seed 24301, one 1920x1080 output, density 1200. The first tidal
// stripping event happens at tick 6848 and the first tidal disruption at tick
// 6850; at tick 8000 the frame carries a live debris stream, partial survivors
// and captured debris. The same inputs reproduce the same events and digest.
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "core/world.h"
#include "test_support.h"

#include <cstdint>
#include <vector>

using namespace galactic;

namespace {

struct Recorder {
    std::vector<Event> events;
    World::EventCursor cursor = 0;

    void pump(World &world)
    {
        for (const Event &event : world.eventsSince(cursor)) {
            events.push_back(event);
        }
        cursor = world.eventCursor();
    }

    std::size_t count(EventKind kind) const
    {
        std::size_t n = 0;
        for (const Event &event : events) {
            if (event.kind == kind) {
                ++n;
            }
        }
        return n;
    }

    std::uint64_t firstTick(EventKind kind) const
    {
        for (const Event &event : events) {
            if (event.kind == kind) {
                return event.tick;
            }
        }
        return 0;
    }
};

bool sameEvents(const std::vector<Event> &a, const std::vector<Event> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].kind != b[i].kind || a[i].tick != b[i].tick
            || a[i].objectId != b[i].objectId || a[i].x != b[i].x
            || a[i].y != b[i].y || a[i].mass != b[i].mass
            || a[i].radius != b[i].radius) {
            return false;
        }
    }
    return true;
}

} // namespace

int main()
{
    constexpr std::uint64_t kSeed = 24301;
    constexpr int kDensity = kDefaultVisualDensity;
    constexpr std::uint64_t kTick = 8000;
    const WorldGeometry geometry = WorldGeometry::rectangle(1920, 1080);

    VisualScene parsedScene = VisualScene::Survey;
    CHECK(parseVisualScene("survey", parsedScene));
    CHECK(parsedScene == VisualScene::Survey);
    for (const char *retired : {"passage", "merger", "starburst", "starburst-poor"})
        CHECK(!parseVisualScene(retired, parsedScene));

    World world = makeVisualWorld(geometry, kSeed, kDensity, VisualScene::Survey);
    World replay = makeVisualWorld(geometry, kSeed, kDensity, VisualScene::Survey);
    CHECK(world.galaxies().size() == 5);
    CHECK(world.starCount() > 40000);
    Recorder worldEvents;
    Recorder replayEvents;
    while (world.tick() < kTick) {
        world.step();
        worldEvents.pump(world);
        replay.step();
        replayEvents.pump(replay);
    }

    CHECK(world.stateDigest() == replay.stateDigest());
    CHECK(sameEvents(worldEvents.events, replayEvents.events));
    CHECK(worldEvents.firstTick(EventKind::StarSupernova) == 1875);
    CHECK(worldEvents.firstTick(EventKind::SupernovaDustCloud) == 1875);

    // The seeded replay has a reproducible first strip and first disruption.
    CHECK(worldEvents.firstTick(EventKind::TidalStripped) == 6848);
    CHECK(worldEvents.firstTick(EventKind::TidalDisrupted) == 6850);
    CHECK(world.tidalStripCount() > 0);
    CHECK(world.tidalDisruptionCount() > 0);
    CHECK(worldEvents.count(EventKind::TidalStripped) == world.tidalStripCount());
    CHECK(worldEvents.count(EventKind::TidalDisrupted) == world.tidalDisruptionCount());
    CHECK(worldEvents.count(EventKind::DebrisCaptured) == world.debrisCapturedCount());
    CHECK(worldEvents.count(EventKind::DebrisEscaped) == world.debrisEscapedCount());
    CHECK(world.debrisCapturedCount() > 0);
    CHECK(world.debrisStrippedMass() > 0.0);
    CHECK(world.debrisCapturedMass() > 0.0);

    // Live stream and mass accounting at the replay tick.
    CHECK(world.debrisCount() > 0);
    CHECK_NEAR(world.debrisStrippedMass(),
               world.debrisMass() + world.debrisCapturedMass()
                   + world.debrisEscapedMass(),
               1e-9);
    const double dustBefore = world.dustRemaining();
    CHECK(dustBefore >= 0.0);

    const RenderFrame frame = buildViewModel(world);
    std::size_t frameDebris = 0;
    for (const RenderObject &object : frame.objects) {
        if (object.kind == RenderKind::Debris) {
            ++frameDebris;
            CHECK(object.radius > 0.0);
            CHECK(object.brightness > 0.0);
        }
    }
    CHECK(frameDebris == world.debrisCount());
    CHECK(frameDebris > 0);

    return gctest::report("core-tidal-survey");
}
