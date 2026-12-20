// One mapping from the World to what is drawn: for one World and tick, the
// Viewer's object list equals the publisher's (simhost) object list. Both come
// from the same core view model through the single shared RenderObject ->
// wire-dict encoder. This is an adapter-level check of the path
// runtime/viewer/viewerworld.cpp takes; it does not launch the Viewer binary.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <QVariantList>
#include <QVariantMap>

#include <cstdint>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();
    const std::uint64_t seed = 0x5EEDULL;

    // A World advanced a fixed number of ticks.
    World world = World::generate(topology, seed);
    for (int i = 0; i < 120; ++i) {
        world.step();
    }

    // Publisher: same seed/topology, stepped to the same tick, then published.
    gc::SimulationHost host(topology, seed);
    while (host.world().tick() < world.tick()) {
        host.stepOnce();
    }
    const gc::PublishFrame frame = host.publish(0.0);

    // Viewer: build the object list from the core view model through the shared
    // encoder, exactly as runtime/viewer/viewerworld.cpp does.
    const RenderFrame viewFrame = buildViewModel(world);
    QVariantList viewerList;
    viewerList.reserve(int(viewFrame.objects.size() + viewFrame.clouds.size()));
    for (const RenderObject &object : viewFrame.objects) {
        viewerList.push_back(gc::objectToMap(object));
    }
    for (const RenderObject &cloud : viewFrame.clouds) {
        viewerList.push_back(gc::objectToMap(cloud));
    }

    CHECK(viewerList.size() == frame.all.size());
    CHECK(viewerList.size() > 0);
    for (int i = 0; i < viewerList.size() && i < frame.all.size(); ++i) {
        CHECK(viewerList[i].toMap() == frame.all[i].toMap());
    }

    return gctest::report("viewer-publisher-parity");
}
