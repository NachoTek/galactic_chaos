// Live D-Bus activation proof (v1.1).
//
// The WorldService is NOT started by this test and receives NO --topology and
// no topology environment: it is activated through its installed .service file
// (the run script points XDG_DATA_HOME at a tree containing it). The client
// publishes the real union from a topology source; the service must generate
// exactly that World. Then the owner is killed, a fresh owner is activated, and
// the client must re-send topology and re-apply the pace it had set.
//
// Invoked by CTest as:
//   dbus-run-session -- bash tests/run-worldservice-activation.sh
// with WORLDSERVICE and ACTIVATION_CLIENT set.
#include "core/visualscene.h"
#include "worldservice/simhost.h"
#include "dbusdecode.h"
#include "topology.h"
#include "worldserviceclient.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <functional>

namespace {

constexpr auto kService = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";

int g_failures = 0;

void check(bool condition, const char *what)
{
    if (condition) {
        std::printf("PASS  %s\n", what);
    } else {
        std::printf("FAIL  %s\n", what);
        ++g_failures;
    }
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate()) {
            return true;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return predicate();
}

QVariantMap serviceSnapshot()
{
    QDBusInterface api(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QDBusConnection::sessionBus());
    const QDBusReply<QVariantMap> reply = api.call(QStringLiteral("Snapshot"));
    if (!reply.isValid()) {
        return {};
    }
    return gc::decodeObjectMap(reply.value());
}

// A v1 subscriber takes a Snapshot and then listens only to Delta. Topology
// and activation are handled by the separate wallpaper client.
class V1Subscriber : public QObject
{
    Q_OBJECT
public:
    ~V1Subscriber() override
    {
        // Closing this connection drops its match and pending traffic
        // without affecting the wallpaper client's connection.
        QDBusConnection::disconnectFromBus(QStringLiteral("legacy-activation-client"));
    }

    bool subscribe(const QVariantMap &snapshot)
    {
        tick = snapshot.value(QStringLiteral("tick")).toULongLong();
        for (const QVariant &entry : gc::decodeObjectArray(snapshot.value(QStringLiteral("objects")))) {
            const auto object = entry.toMap();
            objects.insert(object.value(QStringLiteral("id")).toString(), object);
        }
        return bus.connect(
            QString::fromLatin1(kService), QString::fromLatin1(kPath),
            QString::fromLatin1(kInterface), QStringLiteral("Delta"), this,
            SLOT(onDelta(qulonglong,qulonglong,QVariantList)));
    }

    bool moved = false;

private Q_SLOTS:
    void onDelta(qulonglong nextTick, qulonglong, QVariantList changes)
    {
        if (moved || nextTick <= tick)
            return;
        tick = nextTick;
        for (const QVariant &entry : gc::decodeObjectArray(changes)) {
            const auto change = entry.toMap();
            const auto id = change.value(QStringLiteral("id")).toString();
            if (change.value(QStringLiteral("removed")).toBool()) {
                objects.remove(id);
                continue;
            }
            const auto previous = objects.value(id);
            if (previous.value(QStringLiteral("kind")) == QStringLiteral("star")
                && (previous.value(QStringLiteral("x")) != change.value(QStringLiteral("x"))
                    || previous.value(QStringLiteral("y")) != change.value(QStringLiteral("y")))) {
                moved = true;
                return;
            }
            objects.insert(id, change);
        }
    }

private:
    QDBusConnection bus = QDBusConnection::connectToBus(
        QDBusConnection::SessionBus, QStringLiteral("legacy-activation-client"));
    qulonglong tick = 0;
    QHash<QString, QVariantMap> objects;
};

double serviceSpeed()
{
    QDBusInterface api(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QDBusConnection::sessionBus());
    QVariant value = api.property("speed");
    if (value.canConvert<QDBusVariant>()) {
        value = value.value<QDBusVariant>().variant();
    }
    return value.toDouble();
}

qint64 servicePid()
{
    QDBusInterface bus(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                       QStringLiteral("org.freedesktop.DBus"), QDBusConnection::sessionBus());
    const QDBusReply<uint> reply = bus.call(QStringLiteral("GetConnectionUnixProcessID"),
                                           QString::fromLatin1(kService));
    return reply.isValid() ? qint64(reply.value()) : -1;
}

QVariantList viewList(const QVariantMap &snapshot)
{
    return gc::decodeObjectArray(snapshot.value(QStringLiteral("views")));
}

QString viewIds(const QVariantList &views)
{
    QStringList ids;
    for (const QVariant &entry : views) {
        ids << entry.toMap().value(QStringLiteral("id")).toString();
    }
    return ids.join(QLatin1Char(','));
}

void describeViews(const char *label, const QVariantList &views)
{
    std::printf("activation: %s views=[%s]\n", label, viewIds(views).toLocal8Bit().constData());
    for (const QVariant &entry : views) {
        const QVariantMap v = entry.toMap();
        std::printf("  %s x=%.0f y=%.0f w=%.0f h=%.0f dpr=%.2f\n",
                    v.value(QStringLiteral("id")).toString().toLocal8Bit().constData(),
                    v.value(QStringLiteral("x")).toDouble(), v.value(QStringLiteral("y")).toDouble(),
                    v.value(QStringLiteral("w")).toDouble(), v.value(QStringLiteral("h")).toDouble(),
                    v.value(QStringLiteral("dpr")).toDouble());
    }
}

QVariantList clientUnion()
{
    // A layout the built-in 2x1920x1080 default can never produce.
    QVariantMap a;
    a.insert(QStringLiteral("id"), QStringLiteral("DP-3"));
    a.insert(QStringLiteral("x"), -640.0);
    a.insert(QStringLiteral("y"), -400.0);
    a.insert(QStringLiteral("width"), 640.0);
    a.insert(QStringLiteral("height"), 480.0);
    a.insert(QStringLiteral("dpr"), 1.5);

    QVariantMap b;
    b.insert(QStringLiteral("id"), QStringLiteral("HDMI-A-1"));
    b.insert(QStringLiteral("x"), 0.0);
    b.insert(QStringLiteral("y"), 0.0);
    b.insert(QStringLiteral("width"), 480.0);
    b.insert(QStringLiteral("height"), 320.0);
    b.insert(QStringLiteral("dpr"), 1.0);

    QVariantMap c;
    c.insert(QStringLiteral("id"), QStringLiteral("DP-4"));
    c.insert(QStringLiteral("x"), 600.0);
    c.insert(QStringLiteral("y"), 0.0);
    c.insert(QStringLiteral("width"), 640.0);
    c.insert(QStringLiteral("height"), 400.0);
    c.insert(QStringLiteral("dpr"), 2.0);

    return {a, b, c};
}

bool viewsMatchClient(const QVariantList &views)
{
    const QVariantList expected = clientUnion();
    if (views.size() != expected.size()) {
        return false;
    }
    for (int i = 0; i < views.size(); ++i) {
        const QVariantMap got = views.at(i).toMap();
        const QVariantMap want = expected.at(i).toMap();
        if (got.value(QStringLiteral("id")).toString()
            != want.value(QStringLiteral("id")).toString()) {
            return false;
        }
        if (qAbs(got.value(QStringLiteral("x")).toDouble() - want.value(QStringLiteral("x")).toDouble()) > 1e-6
            || qAbs(got.value(QStringLiteral("y")).toDouble() - want.value(QStringLiteral("y")).toDouble()) > 1e-6
            || qAbs(got.value(QStringLiteral("w")).toDouble() - want.value(QStringLiteral("width")).toDouble()) > 1e-6
            || qAbs(got.value(QStringLiteral("h")).toDouble() - want.value(QStringLiteral("height")).toDouble()) > 1e-6
            || qAbs(got.value(QStringLiteral("dpr")).toDouble() - want.value(QStringLiteral("dpr")).toDouble()) > 1e-6) {
            return false;
        }
    }
    return true;
}

bool snapshotMatchesViewerSurvey(const QVariantMap &snapshot, const QVariantList &input)
{
    std::vector<galactic::DisplayRect> displays;
    for (const QVariant &entry : input) {
        const QVariantMap v = entry.toMap();
        displays.push_back({v.value(QStringLiteral("id")).toString().toStdString(),
                            v.value(QStringLiteral("x")).toDouble(),
                            v.value(QStringLiteral("y")).toDouble(),
                            v.value(QStringLiteral("width")).toDouble(),
                            v.value(QStringLiteral("height")).toDouble(),
                            v.value(QStringLiteral("dpr")).toDouble()});
    }
    const std::uint64_t seed = snapshot.value(QStringLiteral("seed")).toULongLong();
    auto world = galactic::makeVisualWorld(galactic::Topology(displays), seed, 1200,
                                           galactic::VisualScene::Survey);
    const auto tick = snapshot.value(QStringLiteral("tick")).toULongLong();
    while (world.tick() < tick)
        world.step();

    const auto frame = galactic::buildViewModel(world);
    const auto objects = gc::decodeObjectArray(snapshot.value(QStringLiteral("objects")));
    if (objects.size() != qsizetype(frame.objects.size() + frame.clouds.size()))
        return false;

    QHash<QString, QVariantMap> byId;
    for (const QVariant &entry : objects) {
        const auto object = entry.toMap();
        byId.insert(object.value(QStringLiteral("id")).toString(), object);
    }
    const auto matches = [&byId](const galactic::RenderObject &object) {
        return byId.value(QString::number(object.id)) == gc::objectToMap(object);
    };
    return std::all_of(frame.objects.begin(), frame.objects.end(), matches)
        && std::all_of(frame.clouds.begin(), frame.clouds.end(), matches);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // The test client itself supplies topology through the real bridge.
    JsonTopologySource topologySource;
    QVariantList topologyInput = clientUnion();
    for (QVariant &entry : topologyInput) {
        QVariantMap map = entry.toMap();
        // JsonTopologySource accepts width/height already; keep as-is.
        map.insert(QStringLiteral("enabled"), true);
        entry = map;
    }
    // JsonTopologySource::setOutputs parses the same schema.
    topologySource.setOutputs(topologyInput);

    WorldServiceClient client;
    client.setTopologySource(&topologySource);

    check(servicePid() < 0, "no WorldService is running before the client starts (cold bus)");

    client.start();
    const bool ready = waitUntil(
        [&]() { return client.status() == WorldServiceClient::Ready && client.tick() > 0; }, 8000);
    check(ready, "bus activation started the service and the client became Ready");
    check(client.topologyPublished(), "client published its topology to the activated service");

    QVariantMap snap = serviceSnapshot();
    QVariantList views = viewList(snap);
    describeViews("activated", views);
    check(snap.value(QStringLiteral("topologyConfigured")).toBool(),
          "activated service reports a configured topology");
    check(viewsMatchClient(views),
          "activated service World was sized from the client's union (no hardcoded default)");

    check(client.nativeStars() && !client.starPoints().isEmpty()
              && client.sceneObjects().size() < client.objects().size(),
          "the default activated World supplies a native Star batch and diffuse objects");
    const qulonglong firstSeed = snap.value(QStringLiteral("seed")).toULongLong();
    check(snap.contains(QStringLiteral("seed"))
              && snap.value(QStringLiteral("seedText")).toString()
                  == QString::number(firstSeed)
              && firstSeed != 0,
          "unseeded activation reports its chosen fresh 64-bit seed");
    check(snapshotMatchesViewerSurvey(snap, topologyInput),
          "activated Snapshot matches the Viewer survey at its reported seed, topology and tick");

    {
        V1Subscriber legacy;
        check(legacy.subscribe(snap), "v1 subscriber registered for Delta after Snapshot");
        check(waitUntil([&]() { return legacy.moved; }, 10000),
              "v1 Delta carries Star motion under default dense activation");
    }

    WorldServiceClient renderer;
    renderer.setProperty("renderOnly", true);
    renderer.setTopologySource(&topologySource);
    renderer.start();
    check(waitUntil([&]() { return renderer.status() == WorldServiceClient::Ready; }, 10000),
          "a wallpaper client joins the same dense World through its render Snapshot");
    const auto renderTick = renderer.tick();
    check(waitUntil([&]() { return renderer.tick() > renderTick; }, 10000)
              && renderer.nativeStars() && !renderer.starPoints().isEmpty()
              && renderer.sceneObjects().size() < client.objects().size(),
          "the wallpaper receives live native points and the smaller Canvas scene");
    renderer.stop();

    const qint64 firstPid = servicePid();
    check(firstPid > 0, "the activated owner has a process id");

    // Pace persisted in settings is pushed by the wallpaper once; the client
    // remembers it so a restart restores it.
    client.setSpeed(4.0);
    check(waitUntil([&]() { return qAbs(serviceSpeed() - 4.0) < 1e-6; }, 5000),
          "first owner reports the pace set by the client (4x)");

    // Kill the owner (disposable session): a fresh, argument-less activation
    // must size its World again and restore the pace.
    check(firstPid > 0 && ::kill(pid_t(firstPid), SIGKILL) == 0, "killed the first owner");
    check(waitUntil([&]() { return client.status() != WorldServiceClient::Ready; }, 5000),
          "client observed owner loss");

    // Trigger D-Bus activation of a brand-new owner through the same .service.
    client.refresh();
    const bool readyAgain = waitUntil(
        [&]() {
            return client.status() == WorldServiceClient::Ready && client.tick() > 0
                && !client.objects().isEmpty();
        },
        10000);
    check(readyAgain, "a new owner was activated and the client became Ready again");

    const qint64 secondPid = servicePid();
    check(secondPid > 0 && secondPid != firstPid, "the new owner is a different process");

    QVariantMap snap2 = serviceSnapshot();
    QVariantList views2 = viewList(snap2);
    describeViews("replacement", views2);
    check(snap2.value(QStringLiteral("topologyConfigured")).toBool(),
          "replacement owner reports a configured topology");
    check(viewsMatchClient(views2), "topology was re-sent to the replacement owner");
    const qulonglong secondSeed = snap2.value(QStringLiteral("seed")).toULongLong();
    check(secondSeed != firstSeed,
          "a fresh unseeded activation selects a new seed for the replacement owner");
    check(snapshotMatchesViewerSurvey(snap2, topologyInput),
          "replacement Snapshot matches its fresh reported seed");
    check(waitUntil([&]() { return qAbs(serviceSpeed() - 4.0) < 1e-6; }, 5000),
          "persisted pace was re-applied to the replacement owner (4x, not 1x)");

    std::printf("activation: first_pid=%lld second_pid=%lld speed=%.2f\n",
                static_cast<long long>(firstPid), static_cast<long long>(secondPid),
                serviceSpeed());

    // Tear down the disposable owner so the bus/script exits promptly; an
    // orphaned activated child would otherwise hold the test's stderr pipe.
    if (secondPid > 0) {
        ::kill(pid_t(secondPid), SIGKILL);
    }
    client.stop();
    return g_failures == 0 ? 0 : 1;
}

#include "worldservice_activation.moc"
