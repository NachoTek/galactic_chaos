// v1.1 topology activation, adapter level (no session bus).
//
// A service constructed without an explicit topology (the normal bus-activated
// path) must NOT guess a World: it defers until the first client calls
// SetTopology(), then generates exactly from that output set. This test drives
// the real WorldService object directly, so it proves the deferral and the
// SetTopology contract without D-Bus or a compositor.
#include "test_support.h"
#include "worldservice/service.h"

#include <QCoreApplication>
#include <QVariantList>
#include <QVariantMap>

#include <cstdio>

namespace {

QVariantMap view(const char *id, double x, double y, double w, double h, double dpr = 1.0)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromLatin1(id));
    map.insert(QStringLiteral("x"), x);
    map.insert(QStringLiteral("y"), y);
    map.insert(QStringLiteral("w"), w);
    map.insert(QStringLiteral("h"), h);
    map.insert(QStringLiteral("dpr"), dpr);
    return map;
}

QVariantList clientUnion()
{
    // Deliberately NOT the 2x1920x1080 default: a negative-origin 4K primary
    // plus a smaller secondary offset below it, i.e. a layout the built-in
    // default could never match.
    return {
        view("DP-3", -2560.0, -400.0, 2560.0, 1440.0, 1.5),
        view("HDMI-A-1", 0.0, 0.0, 1280.0, 720.0, 1.0),
        view("DP-4", 1280.0, 0.0, 1920.0, 1080.0, 2.0),
    };
}

QVariantList snapshotViews(const QVariantMap &snapshot)
{
    return snapshot.value(QStringLiteral("views")).toList();
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    WorldService service(0x5EEDULL, 1.0 / 30.0, 600);

    // Deferred: no World, no views, no objects, tick stays at 0.
    CHECK(!service.topologyConfigured());
    CHECK(service.tick() == 0);
    CHECK(service.elapsedUsec() == 0);
    CHECK(service.worldTick() == 0);
    CHECK(service.worldElapsedUsec() == 0);
    {
        const QVariantMap snap = service.Snapshot();
        CHECK(snap.value(QStringLiteral("views")).toList().isEmpty());
        CHECK(snap.value(QStringLiteral("objects")).toList().isEmpty());
        CHECK(!snap.value(QStringLiteral("topologyConfigured")).toBool());
    }

    // A pace set before the topology is retained and applied at generation.
    CHECK(service.SetSpeed(3.0));
    CHECK(service.speed() == 3.0);

    // An empty / invalid topology is rejected and leaves the service deferred.
    CHECK(!service.SetTopology({}));
    CHECK(!service.topologyConfigured());
    CHECK(!service.SetTopology({view("bad", 0, 0, 0, 100)}));
    CHECK(!service.topologyConfigured());

    // The client's real union is accepted.
    const QVariantList expected = clientUnion();
    CHECK(service.SetTopology(expected));
    CHECK(service.topologyConfigured());
    CHECK(service.speed() == 3.0);
    CHECK(service.worldTick() == 0);
    CHECK(service.worldElapsedUsec() == 0);

    const QVariantMap snap = service.Snapshot();
    CHECK(snap.value(QStringLiteral("topologyConfigured")).toBool());
    CHECK(!snap.value(QStringLiteral("objects")).toList().isEmpty());

    const QVariantList views = snapshotViews(snap);
    CHECK(views.size() == expected.size());
    for (int i = 0; i < views.size() && i < expected.size(); ++i) {
        const QVariantMap got = views.at(i).toMap();
        const QVariantMap want = expected.at(i).toMap();
        CHECK(got.value(QStringLiteral("id")).toString()
              == want.value(QStringLiteral("id")).toString());
        CHECK_NEAR(got.value(QStringLiteral("x")).toDouble(),
                   want.value(QStringLiteral("x")).toDouble(), 1e-9);
        CHECK_NEAR(got.value(QStringLiteral("y")).toDouble(),
                   want.value(QStringLiteral("y")).toDouble(), 1e-9);
        CHECK_NEAR(got.value(QStringLiteral("w")).toDouble(),
                   want.value(QStringLiteral("w")).toDouble(), 1e-9);
        CHECK_NEAR(got.value(QStringLiteral("h")).toDouble(),
                   want.value(QStringLiteral("h")).toDouble(), 1e-9);
        CHECK_NEAR(got.value(QStringLiteral("dpr")).toDouble(),
                   want.value(QStringLiteral("dpr")).toDouble(), 1e-9);
    }

    // First writer wins: a late SetTopology never regenerates the World.
    CHECK(!service.SetTopology({view("late", 0, 0, 800, 600)}));
    const QVariantList after = snapshotViews(service.Snapshot());
    CHECK(after.size() == expected.size());
    CHECK(after.at(0).toMap().value(QStringLiteral("id")).toString()
          == QStringLiteral("DP-3"));

    // RefreshTopology requires the real D-Bus unique sender that performed
    // SetTopology; a direct adapter call has no D-Bus sender and is rejected.
    CHECK(!service.RefreshTopology({view("direct", 0, 0, 800, 600)}));
    const QVariantList afterDirect = snapshotViews(service.Snapshot());
    CHECK(afterDirect.size() == expected.size());
    CHECK(afterDirect.at(0).toMap().value(QStringLiteral("id")).toString()
          == QStringLiteral("DP-3"));

    // Explicit topology (CLI/env/default) is already configured and has no
    // first SetTopology writer, so both methods reject without changing views.
    {
        galactic::Topology explicitTopology({
            galactic::DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
            galactic::DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
        });
        WorldService explicitService(explicitTopology, 0x5EEDULL, 1.0 / 30.0, 600);
        CHECK(explicitService.topologyConfigured());
        CHECK(!explicitService.SetTopology({view("late", 0, 0, 800, 600)}));
        CHECK(!explicitService.RefreshTopology({view("late", 0, 0, 800, 600)}));
        const QVariantList explicitViews = snapshotViews(explicitService.Snapshot());
        CHECK(explicitViews.size() == 2);
        CHECK(explicitViews.at(0).toMap().value(QStringLiteral("id")).toString()
              == QStringLiteral("DP-1"));
        CHECK(explicitViews.at(1).toMap().value(QStringLiteral("id")).toString()
              == QStringLiteral("DP-2"));
    }

    return gctest::report("worldservice-topology-defer");
}
