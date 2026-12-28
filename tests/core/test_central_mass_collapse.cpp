// Ticket #76: dense cores grow by merging and collapse by local mass.
//
// A merged dense core stays a dense core below the tunable collapse threshold
// and becomes a central black hole at or above it. A galaxy merger involving
// an existing central black hole keeps one black hole with the combined mass.
// The old elapsed-time release of roaming holes is gone, and a quiet Cycle can
// end on dust depletion without a new black hole.
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "core/world.h"
#include "scripted_scene_fixture.h"
#include "test_support.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

Topology fourDisplays()
{
    return Topology({DisplayRect{"A", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"B", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"C", 0.0, 1080.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"D", 1920.0, 1080.0, 1920.0, 1080.0, 1.5}});
}

std::size_t countKind(const World &world, EventKind kind)
{
    std::size_t count = 0;
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            ++count;
        }
    }
    return count;
}

const Event *firstKind(const World &world, EventKind kind)
{
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            return &event;
        }
    }
    return nullptr;
}

WorldConfig mergeConfig()
{
    WorldConfig config;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.enableStarMergers = false;
    config.galaxyInitialSpeedMax = 0.0;
    config.galaxyMergeRadiusFactor = 1.0;
    config.galaxyMergeFlingImpulse = 0.0;
    return config;
}

// Keep two generated galaxies and place them at chosen centres with zero bulk
// velocity, so the next step is a controlled merge independent of seeded motion.
void placePair(World &world, const Vec2 &centerA, const Vec2 &centerB)
{
    auto &galaxies = world.galaxies();
    galaxies.resize(2);
    for (std::size_t i = 0; i < galaxies.size(); ++i) {
        Galaxy &galaxy = galaxies[i];
        galaxy.center = i == 0 ? centerA : centerB;
        galaxy.central.position = galaxy.center;
        galaxy.velocity = Vec2{};
    }
}

std::set<std::uint64_t> starIds(const Galaxy &galaxy)
{
    std::set<std::uint64_t> ids;
    for (const Star &star : galaxy.stars) {
        ids.insert(star.id);
    }
    return ids;
}

bool sameEventSequence(const std::vector<Event> &a, const std::vector<Event> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].kind != b[i].kind || a[i].tick != b[i].tick || a[i].objectId != b[i].objectId) {
            return false;
        }
        if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].mass != b[i].mass
            || a[i].radius != b[i].radius) {
            return false;
        }
    }
    return true;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();

    // --- The default threshold sits above freshly seeded dense cores ------
    {
        const WorldConfig defaults;
        CHECK(defaults.denseCoreCollapseMassThreshold > 0.0);
        bool sawDenseCore = false;
        bool everyDenseCoreBelowThreshold = true;
        const std::uint64_t seeds[] = {7, 80, 81, 91, 24301};
        for (std::uint64_t seed : seeds) {
            const World world = World::generate(fourDisplays(), seed, defaults);
            for (const Galaxy &galaxy : world.galaxies()) {
                if (galaxy.central.type == CentralMassType::DenseCore) {
                    sawDenseCore = true;
                    everyDenseCoreBelowThreshold =
                        everyDenseCoreBelowThreshold
                        && galaxy.central.mass < defaults.denseCoreCollapseMassThreshold;
                }
            }
        }
        CHECK(sawDenseCore);
        CHECK(everyDenseCoreBelowThreshold);
    }

    // --- Two dense cores below the threshold stay a dense core ------------
    {
        const WorldConfig config = mergeConfig();
        World world = World::generate(topology, 101, config);
        const Vec2 centerA{800.0, 500.0};
        const Vec2 centerB{900.0, 500.0};
        placePair(world, centerA, centerB);
        auto &galaxies = world.galaxies();
        galaxies[0].central.type = CentralMassType::DenseCore;
        galaxies[1].central.type = CentralMassType::DenseCore;
        galaxies[0].central.mass = 3000.0;
        galaxies[1].central.mass = 3999.0;
        const std::set<std::uint64_t> idsA = starIds(galaxies[0]);
        const std::set<std::uint64_t> idsB = starIds(galaxies[1]);
        const std::size_t starsBefore = world.starCount();
        const double pairMass = 3000.0 + 3999.0;
        const Vec2 expectedMid = centerA + (centerB - centerA) * (3999.0 / pairMass);

        world.step();

        CHECK(world.galaxies().size() == 1);
        CHECK(world.galaxyMerges() == 1);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        CHECK(world.blackHolesFormed() == 0);
        CHECK(world.blackHoles().empty());
        const Galaxy &merged = world.galaxies().front();
        CHECK(merged.central.type == CentralMassType::DenseCore);
        CHECK_NEAR(merged.central.mass, pairMass, 1e-9);
        CHECK_NEAR(merged.center.x, expectedMid.x, 1e-9);
        CHECK_NEAR(merged.center.y, expectedMid.y, 1e-9);
        CHECK_NEAR(merged.central.position.x, expectedMid.x, 1e-9);
        CHECK_NEAR(merged.central.position.y, expectedMid.y, 1e-9);
        CHECK(merged.stars.size() == starsBefore);
        for (std::uint64_t id : idsA) {
            bool found = false;
            for (const Star &star : merged.stars) {
                found = found || star.id == id;
            }
            CHECK(found);
        }
        for (std::uint64_t id : idsB) {
            bool found = false;
            for (const Star &star : merged.stars) {
                found = found || star.id == id;
            }
            CHECK(found);
        }
    }

    // --- Below, at and above a tunable threshold --------------------------
    struct ThresholdCase {
        double massA;
        double massB;
        bool expectBlackHole;
    };
    const ThresholdCase thresholdCases[] = {
        {2499.0, 2500.0, false}, // 4999: below
        {2500.0, 2500.0, true},  // 5000: at
        {2500.0, 2600.0, true},  // 5100: above
    };
    for (const ThresholdCase &testCase : thresholdCases) {
        WorldConfig config = mergeConfig();
        config.denseCoreCollapseMassThreshold = 5000.0;
        World world = World::generate(topology, 102, config);
        const Vec2 centerA{700.0, 450.0};
        const Vec2 centerB{850.0, 550.0};
        placePair(world, centerA, centerB);
        auto &galaxies = world.galaxies();
        galaxies[0].central.type = CentralMassType::DenseCore;
        galaxies[1].central.type = CentralMassType::DenseCore;
        galaxies[0].central.mass = testCase.massA;
        galaxies[1].central.mass = testCase.massB;
        const std::size_t starsBefore = world.starCount();
        const double combined = testCase.massA + testCase.massB;
        const Vec2 expectedMid = centerA + (centerB - centerA) * (testCase.massB / combined);

        world.step();

        CHECK(world.galaxies().size() == 1);
        CHECK(world.galaxyMerges() == 1);
        CHECK(world.starCount() == starsBefore);
        const Galaxy &merged = world.galaxies().front();
        CHECK(merged.central.mass == combined);
        CHECK(merged.center.x == expectedMid.x);
        CHECK(merged.center.y == expectedMid.y);
        CHECK(merged.central.position.x == expectedMid.x);
        CHECK(merged.central.position.y == expectedMid.y);
        if (testCase.expectBlackHole) {
            CHECK(merged.central.type == CentralMassType::BlackHole);
            CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
            CHECK(countKind(world, EventKind::BlackHoleFormed) == 1);
            CHECK(world.blackHolesFormed() == 1);
            CHECK(world.blackHoles().empty()); // central, not roaming
            const Event *formed = firstKind(world, EventKind::BlackHoleFormed);
            CHECK(formed != nullptr);
            if (formed != nullptr) {
                CHECK(formed->tick == world.tick());
                CHECK(formed->objectId == merged.central.id);
                CHECK(formed->mass == combined);
                CHECK(formed->x == expectedMid.x);
                CHECK(formed->y == expectedMid.y);
                CHECK(formed->radius > 0.0);
            }
        } else {
            CHECK(merged.central.type == CentralMassType::DenseCore);
            CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
            CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
            CHECK(world.blackHolesFormed() == 0);
            CHECK(world.blackHoles().empty());
        }
    }

    // --- A merge involving an existing central black hole keeps one --------
    // It keeps the full combined mass as a central black hole and never emits
    // a new formation event, whether or not the mass exceeds the threshold.
    const std::pair<CentralMassType, CentralMassType> holeCases[] = {
        {CentralMassType::BlackHole, CentralMassType::DenseCore},
        {CentralMassType::DenseCore, CentralMassType::BlackHole},
        {CentralMassType::BlackHole, CentralMassType::BlackHole},
    };
    const double holeMasses[][2] = {{1500.0, 2000.0}, {3000.0, 3000.0}};
    for (const auto &types : holeCases) {
        for (const auto &masses : holeMasses) {
            WorldConfig config = mergeConfig();
            config.denseCoreCollapseMassThreshold = 5000.0;
            World world = World::generate(topology, 103, config);
            if (types.first == CentralMassType::BlackHole
                && types.second == CentralMassType::BlackHole) {
                // #80: two central black holes merge only on horizon contact.
                const double horizonSum =
                    blackHoleHorizonRadius(masses[0], config)
                    + blackHoleHorizonRadius(masses[1], config);
                placePair(world, Vec2{800.0, 500.0},
                          Vec2{800.0 + 0.9 * horizonSum, 500.0});
            } else {
                placePair(world, Vec2{800.0, 500.0}, Vec2{850.0, 500.0});
            }
            auto &galaxies = world.galaxies();
            galaxies[0].central.type = types.first;
            galaxies[1].central.type = types.second;
            galaxies[0].central.mass = masses[0];
            galaxies[1].central.mass = masses[1];
            const std::size_t starsBefore = world.starCount();
            CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);

            world.step();

            CHECK(world.galaxies().size() == 1);
            CHECK(world.galaxyMerges() == 1);
            CHECK(world.starCount() == starsBefore);
            CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
            CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
            CHECK(world.blackHolesFormed() == 0);
            CHECK(world.blackHoles().empty());
            const Galaxy &merged = world.galaxies().front();
            CHECK(merged.central.type == CentralMassType::BlackHole);
            CHECK(merged.central.mass == masses[0] + masses[1]);
        }
    }

    // --- Controlled demos suppress births but keep seeded centers ----------
    {
        World suppressed = gc_fixture::makeScriptedWorld(
            topology, 24301, 12, gc_fixture::ScriptedScene::Merger);
        CHECK(!suppressed.config().enableBlackHoles);
        auto &suppressedGalaxies = suppressed.galaxies();
        suppressedGalaxies.resize(2);
        for (Galaxy &galaxy : suppressedGalaxies) {
            galaxy.center = Vec2{960.0, 540.0};
            galaxy.central.position = galaxy.center;
            galaxy.central.type = CentralMassType::DenseCore;
            galaxy.central.mass = 5000.0;
            galaxy.velocity = Vec2{};
        }
        suppressed.step();
        CHECK(suppressed.galaxies().size() == 1);
        CHECK(suppressed.galaxyMerges() == 1);
        CHECK(suppressed.galaxies().front().central.type == CentralMassType::DenseCore);
        CHECK(suppressed.galaxies().front().central.mass == 10000.0);
        CHECK(countKind(suppressed, EventKind::BlackHoleFormed) == 0);
        CHECK(suppressed.blackHolesFormed() == 0);
        CHECK(suppressed.blackHoles().empty());
        const RenderFrame suppressedFrame = buildViewModel(suppressed);
        bool denseCoreRendered = false;
        for (const RenderObject &object : suppressedFrame.objects) {
            if (object.id == suppressed.galaxies().front().central.id) {
                denseCoreRendered = object.kind == RenderKind::CentralMass;
            }
        }
        CHECK(denseCoreRendered);

        World seeded = gc_fixture::makeScriptedWorld(
            topology, 24301, 12, gc_fixture::ScriptedScene::Merger);
        auto &seededGalaxies = seeded.galaxies();
        seededGalaxies.resize(2);
        seededGalaxies[0].central.type = CentralMassType::BlackHole;
        seededGalaxies[0].central.mass = 3000.0;
        seededGalaxies[1].central.type = CentralMassType::DenseCore;
        seededGalaxies[1].central.mass = 3000.0;
        for (Galaxy &galaxy : seededGalaxies) {
            galaxy.center = Vec2{960.0, 540.0};
            galaxy.central.position = galaxy.center;
            galaxy.velocity = Vec2{};
        }
        seeded.step();
        CHECK(seeded.galaxies().size() == 1);
        CHECK(seeded.galaxyMerges() == 1);
        CHECK(seeded.galaxies().front().central.type == CentralMassType::BlackHole);
        CHECK(seeded.galaxies().front().central.mass == 6000.0);
        CHECK(countKind(seeded, EventKind::BlackHoleFormed) == 0);
        CHECK(seeded.blackHolesFormed() == 0);
        const RenderFrame seededFrame = buildViewModel(seeded);
        bool holeRendered = false;
        for (const RenderObject &object : seededFrame.objects) {
            if (object.id == seeded.galaxies().front().central.id) {
                holeRendered = object.kind == RenderKind::BlackHole;
            }
        }
        CHECK(holeRendered);
    }

    // --- The elapsed clock never releases a roaming hole -------------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        World world = World::generate(topology, 76, config);
        auto &galaxies = world.galaxies();
        CHECK(galaxies.size() >= 2);
        galaxies[0].central.type = CentralMassType::BlackHole;
        galaxies[0].central.mass = 4000.0;
        galaxies[1].central.type = CentralMassType::DenseCore;
        galaxies[1].central.mass = 9000.0; // above threshold, but no merger happened
        std::vector<CentralMassType> types;
        std::vector<double> masses;
        for (const Galaxy &galaxy : galaxies) {
            types.push_back(galaxy.central.type);
            masses.push_back(galaxy.central.mass);
        }
        const int steps = static_cast<int>(2600.0 * 120.0); // past the old 2520 s gate
        for (int i = 0; i < steps; ++i) {
            world.step();
        }
        CHECK(world.elapsedSeconds() > 2520.0);
        CHECK(world.blackHoleCount() == 0);
        CHECK(world.blackHolesFormed() == 0);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        CHECK(world.galaxies().size() == types.size());
        for (std::size_t i = 0; i < world.galaxies().size(); ++i) {
            CHECK(world.galaxies()[i].central.type == types[i]);
            if (types[i] == CentralMassType::BlackHole) {
                // A central black hole may still grow from local debris/star
                // feeding (#81); the clock never creates or moves one.
                CHECK(world.galaxies()[i].central.mass >= masses[i] - 1e-9);
            } else {
                CHECK(world.galaxies()[i].central.mass == masses[i]);
            }
        }
    }

    // --- A quiet Cycle ends on dust depletion with no new formation --------
    {
        WorldConfig config;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000000.0;
        config.dust.starFormationDustCost = 1.0;
        config.dust.starFormationMeanIntervalSeconds = 0.1;
        config.cycle.collapseDurationSeconds = 1.0;
        World world = World::generate(topology, 76, config);
        CHECK(world.initialDust() > 0.0);
        for (int i = 0; i < 2400 && !world.cycle().endgameReached(); ++i) {
            world.step();
        }
        CHECK(world.cycle().endgameReached());
        CHECK(world.cyclePhase() == CyclePhase::Collapse);
        CHECK(countKind(world, EventKind::DustDepleted) == 1);
        CHECK(countKind(world, EventKind::EndgameReached) == 1);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        CHECK(world.blackHolesFormed() == 0);
        CHECK(world.blackHoleCount() == 0);
    }

    // --- Seeded runs replay the same mergers, births and Frames ------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.enableStarMergers = false;
        config.galaxyInitialSpeedMax = 60.0;
        config.galaxyMaxSpeed = 120.0;
        config.galaxyMergeRadiusFactor = 0.8;
        config.denseCoreCollapseMassThreshold = 3000.0;

        World a = World::generate(fourDisplays(), 91, config);
        World b = World::generate(fourDisplays(), 91, config);
        CHECK(a.stateDigest() == b.stateDigest());
        std::vector<Event> eventsA;
        std::vector<Event> eventsB;
        World::EventCursor cursorA = a.eventCursor();
        World::EventCursor cursorB = b.eventCursor();
        for (int i = 0; i < 6000; ++i) {
            a.step();
            b.step();
            for (const Event &event : a.eventsSince(cursorA)) {
                eventsA.push_back(event);
            }
            for (const Event &event : b.eventsSince(cursorB)) {
                eventsB.push_back(event);
            }
            cursorA = a.eventCursor();
            cursorB = b.eventCursor();
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(sameEventSequence(eventsA, eventsB));
        CHECK(a.galaxyMerges() > 0);
        CHECK(a.blackHolesFormed() > 0);
        CHECK(a.blackHoles().empty()); // births are central, not roaming
        CHECK(a.blackHolesFormed() == countKind(a, EventKind::BlackHoleFormed));
        std::size_t births = 0;
        bool everyBirthWasCollapseOfMerger = true;
        for (const Event &event : eventsA) {
            if (event.kind != EventKind::BlackHoleFormed) {
                continue;
            }
            ++births;
            bool matchedMerger = false;
            for (const Event &other : eventsA) {
                if (other.kind == EventKind::GalaxyMerged && other.tick == event.tick
                    && other.x == event.x && other.y == event.y) {
                    matchedMerger = true;
                    break;
                }
            }
            everyBirthWasCollapseOfMerger = everyBirthWasCollapseOfMerger && matchedMerger;
        }
        CHECK(births > 0);
        CHECK(everyBirthWasCollapseOfMerger);

        const RenderFrame frameA = buildViewModel(a);
        const RenderFrame frameB = buildViewModel(b);
        CHECK(frameA.objects.size() == frameB.objects.size());
        bool framesMatch = frameA.objects.size() == frameB.objects.size();
        for (std::size_t i = 0; framesMatch && i < frameA.objects.size(); ++i) {
            const RenderObject &left = frameA.objects[i];
            const RenderObject &right = frameB.objects[i];
            framesMatch = left.id == right.id && left.kind == right.kind && left.x == right.x
                && left.y == right.y && left.radius == right.radius;
        }
        CHECK(framesMatch);
    }

    return gctest::report("core-central-mass-collapse");
}
