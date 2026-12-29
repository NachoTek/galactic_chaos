// Ticket #24: object lifecycle over the WorldService publish seam.
//
// Adapter-level, deterministic, no D-Bus: drives SimulationHost directly and
// inspects the publish frames the service would emit. Proves
//   1. a star removed by a supernova produces exactly one tombstone in the
//      frame where it disappears, a companion supernova-remnant cloud, and
//      never returns;
//   2. black holes are published with their own kind and their removal is
//      tombstoned too;
//   3. a client that replays the recorded change log from an earlier snapshot
//      converges on the same object set as a fresh snapshot across removals
//      (the QueryDelta equivalence, minus the transport).
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

std::string idOf(const QVariantMap &map)
{
    return map.value(QStringLiteral("id")).toString().toStdString();
}

std::string kindOf(const QVariantMap &map)
{
    return map.value(QStringLiteral("kind")).toString().toStdString();
}

bool isRemoval(const QVariantMap &map)
{
    return map.value(QStringLiteral("removed")).toBool();
}

std::map<std::string, QVariantMap> asMap(const QVariantList &objects)
{
    std::map<std::string, QVariantMap> out;
    for (const QVariant &entry : objects) {
        const QVariantMap map = entry.toMap();
        out[idOf(map)] = map;
    }
    return out;
}

std::set<std::string> idsOf(const QVariantList &objects)
{
    std::set<std::string> out;
    for (const QVariant &entry : objects) {
        out.insert(idOf(entry.toMap()));
    }
    return out;
}

QVariantMap findById(const QVariantList &objects, const std::string &id)
{
    for (const QVariant &entry : objects) {
        const QVariantMap map = entry.toMap();
        if (idOf(map) == id) {
            return map;
        }
    }
    return {};
}

// A client-side replay of the wire protocol: full-object assignment for state
// changes, erase for `removed: true` tombstones. Mirrors WorldServiceClient's
// applyDelta for whole objects.
struct ReplayClient {
    std::map<std::string, QVariantMap> objects;

    void apply(const QVariantList &changes)
    {
        for (const QVariant &entry : changes) {
            const QVariantMap map = entry.toMap();
            const std::string id = idOf(map);
            if (id.empty()) {
                continue;
            }
            if (isRemoval(map)) {
                objects.erase(id);
            } else {
                objects[id] = map;
            }
        }
    }

    void reset(const QVariantList &snapshot)
    {
        objects = asMap(snapshot);
    }
};

struct FrameRecord {
    std::uint64_t tick = 0;
    QVariantList changed;
    QVariantList all;
};

// Runs the seeded scenario and records every publish frame.
std::vector<FrameRecord> runScenario(const WorldConfig &config, std::uint64_t seed, int publishes,
                                     int stepsPerPublish = 4)
{
    gc::SimulationHost host(oneDisplay(), seed, config);
    std::vector<FrameRecord> frames;
    frames.reserve(static_cast<std::size_t>(publishes) + 1);
    // Epoch-0 publish, as the service does before it starts its clock.
    const gc::PublishFrame epoch = host.publish(0.0);
    frames.push_back(FrameRecord{epoch.tick, epoch.changed, epoch.all});
    for (int i = 1; i <= publishes; ++i) {
        for (int s = 0; s < stepsPerPublish; ++s) {
            host.stepOnce();
        }
        const gc::PublishFrame frame = host.publish(double(i) * 0.001);
        frames.push_back(FrameRecord{frame.tick, frame.changed, frame.all});
    }
    return frames;
}

// 1. Supernova removal: tombstone exactly where the star vanishes, a dust
// cloud appears in the same frame at its last position, and the id never
// comes back.
void testSupernovaRemoval()
{
    WorldConfig config;
    config.massiveStarLifespan = 4.0;
    config.maxStarMass = 25.0; // above the black-hole threshold, so holes form too
    const std::vector<FrameRecord> frames = runScenario(config, 7, 1200);

    bool sawSupernovaRemoval = false;
    bool sawBlackHole = false;
    bool sawNebula = false;
    bool cloudWellFormed = false;
    std::set<std::string> removedIds;
    std::uint64_t removalTick = 0;

    for (std::size_t f = 1; f < frames.size(); ++f) {
        const FrameRecord &frame = frames[f];
        const std::set<std::string> ids = idsOf(frame.all);

        // Every id removed earlier stays gone in every later frame.
        for (const std::string &gone : removedIds) {
            CHECK(ids.count(gone) == 0);
        }

        for (const QVariant &entry : frame.changed) {
            const QVariantMap map = entry.toMap();
            if (isRemoval(map)) {
                continue;
            }
            if (map.value(QStringLiteral("kind")).toString() == QLatin1String("supernova-remnant")) {
                cloudWellFormed = cloudWellFormed
                    || (map.contains(QStringLiteral("radius"))
                        && map.contains(QStringLiteral("brightness"))
                        && map.contains(QStringLiteral("r")) && map.contains(QStringLiteral("g"))
                        && map.contains(QStringLiteral("b"))
                        && map.value(QStringLiteral("radius")).toDouble() > 0.0);
            }
        }
        // Clouds are published in the object stream even when they are static
        // for the frame, so look at the full set for kind coverage.
        for (const QVariant &entry : frame.all) {
            const std::string kind = kindOf(entry.toMap());
            if (kind == "blackhole") {
                sawBlackHole = true;
            }
            if (kind == "nebula") {
                sawNebula = true;
            }
        }

        if (sawSupernovaRemoval) {
            continue;
        }

        const std::set<std::string> previous = idsOf(frames[f - 1].all);
        for (const std::string &gone : previous) {
            if (ids.count(gone) != 0) {
                continue;
            }
            // A removal happened in this frame. It must be tombstoned exactly
            // once, here, and it must have been a star.
            int tombstones = 0;
            bool starTombstone = false;
            for (const QVariant &entry : frame.changed) {
                const QVariantMap map = entry.toMap();
                if (isRemoval(map) && idOf(map) == gone) {
                    ++tombstones;
                    starTombstone = kindOf(map) == "star";
                }
            }
            CHECK(tombstones == 1);
            CHECK(starTombstone);

            // A supernova leaves a dust cloud at the vanished star's position.
            const QVariantMap before = findById(frames[f - 1].all, gone);
            CHECK(!before.isEmpty());
            bool companionCloud = false;
            if (!before.isEmpty()) {
                const double bx = before.value(QStringLiteral("x")).toDouble();
                const double by = before.value(QStringLiteral("y")).toDouble();
                const std::set<std::string> previousIds = idsOf(frames[f - 1].all);
                for (const QVariant &entry : frame.all) {
                    const QVariantMap map = entry.toMap();
                    if (kindOf(map) != "supernova-remnant" || previousIds.count(idOf(map)) != 0) {
                        continue;
                    }
                    // A cloud born in this frame, near where the star was a
                    // few physics steps earlier (the star keeps moving).
                    const double dx = map.value(QStringLiteral("x")).toDouble() - bx;
                    const double dy = map.value(QStringLiteral("y")).toDouble() - by;
                    if (std::sqrt(dx * dx + dy * dy) < 60.0) {
                        companionCloud = true;
                    }
                }
            }
            CHECK(companionCloud);

            sawSupernovaRemoval = true;
            removalTick = frame.tick;
            removedIds.insert(gone);
            break;
        }
    }

    CHECK(sawSupernovaRemoval);
    CHECK(sawBlackHole);
    CHECK(sawNebula);
    CHECK(cloudWellFormed);
    // The removal happened while the stream was running, not at the end.
    CHECK(removalTick > 0 && removalTick < frames.back().tick);
}

// 2. Black holes have their own kind and their dissipation is tombstoned.
void testBlackHoleLifecycle()
{
    WorldConfig config;
    config.minStarMass = 18.0;
    config.maxStarMass = 30.0;
    config.massiveStarLifespan = 1.0;
    config.blackHoleStarMassThreshold = 18.0;
    // Starve the holes quickly so a removal is observed in a short run.
    config.blackHoleShrinkPerSecond = 40.0;
    config.blackHoleIdleSeconds = 0.5;
    config.blackHoleDissipateIdleSeconds = 1.5;
    config.blackHoleMinMass = 1.0;

    const std::vector<FrameRecord> frames = runScenario(config, 11, 3000);

    bool sawHole = false;
    bool sawHoleRemoval = false;
    std::string holeId;
    for (const FrameRecord &frame : frames) {
        for (const QVariant &entry : frame.all) {
            if (kindOf(entry.toMap()) == "blackhole") {
                sawHole = true;
            }
        }
        if (sawHoleRemoval) {
            CHECK(idsOf(frame.all).count(holeId) == 0);
            continue;
        }
        for (const QVariant &entry : frame.changed) {
            const QVariantMap map = entry.toMap();
            if (isRemoval(map) && kindOf(map) == "blackhole") {
                sawHoleRemoval = true;
                holeId = idOf(map);
                break;
            }
        }
    }
    CHECK(sawHole);
    CHECK(sawHoleRemoval);
}

// 3. Replaying the change log from an earlier snapshot (the QueryDelta path)
// yields exactly the fresh snapshot object set across removals.
void testReplayEqualsSnapshot()
{
    WorldConfig config;
    config.massiveStarLifespan = 3.0;
    config.maxStarMass = 25.0;

    const std::vector<FrameRecord> frames = runScenario(config, 23, 1500);

    // Start the replay at an earlier full snapshot.
    const std::size_t start = 300;
    const std::size_t end = frames.size() - 1;
    ReplayClient client;
    client.reset(frames[start].all);

    bool removalInsideWindow = false;
    std::size_t removals = 0;
    for (std::size_t f = start + 1; f <= end; ++f) {
        const std::size_t before = client.objects.size();
        client.apply(frames[f].changed);
        if (client.objects.size() < before) {
            removalInsideWindow = true;
            ++removals;
        }
    }

    const std::map<std::string, QVariantMap> expected = asMap(frames[end].all);
    CHECK(removalInsideWindow);
    CHECK(removals > 0);
    CHECK(client.objects.size() == expected.size());

    std::set<std::string> replayedIds;
    for (const auto &entry : client.objects) {
        replayedIds.insert(entry.first);
    }
    CHECK(replayedIds == idsOf(frames[end].all));

    // Every object the replayed client holds must match the fresh snapshot.
    std::size_t compared = 0;
    for (const auto &entry : expected) {
        const auto it = client.objects.find(entry.first);
        CHECK(it != client.objects.end());
        if (it == client.objects.end()) {
            continue;
        }
        const QVariantMap &a = it->second;
        const QVariantMap &b = entry.second;
        CHECK(kindOf(a) == kindOf(b));
        CHECK(a.value(QStringLiteral("x")).toDouble() == b.value(QStringLiteral("x")).toDouble());
        CHECK(a.value(QStringLiteral("y")).toDouble() == b.value(QStringLiteral("y")).toDouble());
        CHECK(a.value(QStringLiteral("brightness")).toDouble()
              == b.value(QStringLiteral("brightness")).toDouble());
        ++compared;
    }
    CHECK(compared == expected.size());
    CHECK(compared > 0);
}

} // namespace

int main()
{
    testSupernovaRemoval();
    testBlackHoleLifecycle();
    testReplayEqualsSnapshot();
    return gctest::report("worldservice-lifecycle");
}
