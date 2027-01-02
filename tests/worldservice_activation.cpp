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
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMetaType>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <functional>
#include <limits>

namespace {

constexpr auto kService = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";
constexpr int kProbeTimeoutMs = 1000;

int g_failures = 0;

void check(bool condition, const char *what)
{
    if (condition) {
        std::printf("PASS  %s\n", what);
    } else {
        std::printf("FAIL  %s\n", what);
        ++g_failures;
    }
    std::fflush(stdout);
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

class FrameFixture : public QDBusVirtualObject
{
public:
    bool dense = false;

    QString introspect(const QString &) const override { return {}; }

    bool handleMessage(const QDBusMessage &request, const QDBusConnection &bus) override
    {
        if (request.member() == QStringLiteral("Get"))
            return bus.send(request.createReply(QVariant::fromValue(QDBusVariant(1.0))));
        if (request.member() != QStringLiteral("SnapshotRender")
            && request.member() != QStringLiteral("Snapshot"))
            return false;

        QVariantMap snapshot{{QStringLiteral("tick"), 1ULL},
                             {QStringLiteral("objects"), QVariantList{canvasObject(1)}}};
        if (dense) {
            snapshot.insert(QStringLiteral("nativeStars"), true);
            snapshot.insert(QStringLiteral("starPoints"), QByteArray());
        }
        return bus.send(request.createReply(QVariant(snapshot)));
    }

    static QVariantMap canvasObject(int x)
    {
        return {{QStringLiteral("id"), QStringLiteral("fixture-star")},
                {QStringLiteral("kind"), QStringLiteral("star")}, {QStringLiteral("x"), x}};
    }
};

void checkFrameHandoff()
{
    auto sender = QDBusConnection::connectToBus(QDBusConnection::SessionBus,
                                                QStringLiteral("frame-fixture"));
    FrameFixture fixture;
    const auto path = QString::fromLatin1(kPath);
    const auto service = QString::fromLatin1(kService);
    if (!sender.registerVirtualObject(path, &fixture) || !sender.registerService(service)) {
        check(false, "registered deterministic World1 Frame fixture");
        return;
    }
    auto send = [&](const QString &signal, qulonglong tick, const QVariantList &scene,
                    const QVariant &points = {}) {
        auto message = QDBusMessage::createSignal(path, QString::fromLatin1(kInterface), signal);
        message << tick << (tick * 8333);
        if (points.isValid())
            message << points;
        message << QVariant(scene);
        check(sender.send(message), "sent fixture World1 update");
    };

    {
        WorldServiceClient receiver;
        receiver.setProperty("renderOnly", true);
        QList<QVariantMap> published;
        QObject::connect(&receiver, &WorldServiceClient::frameChanged,
                         [&]() { published.append(receiver.frame().toMap()); });
        receiver.start();
        check(waitUntil([&]() { return receiver.status() == WorldServiceClient::Ready; }, 3000)
                  && published.size() == 1
                  && !published.constFirst().contains(QStringLiteral("starPoints")),
              "ordinary wallpaper Snapshot publishes a Canvas-only Frame");
        send(QStringLiteral("Delta"), 2, {});
        check(waitUntil([&]() { return receiver.tick() == 2; }, 3000) && published.size() == 1
                  && receiver.frame().toMap().value(QStringLiteral("tick")).toULongLong() == 1,
              "tick-only Delta advances the clock without publishing a Frame");
        send(QStringLiteral("Delta"), 3, {FrameFixture::canvasObject(3)});
        check(waitUntil([&]() { return published.size() >= 2; }, 3000)
                  && published.size() == 2
                  && published.constLast().value(QStringLiteral("tick")).toULongLong() == 3
                  && published.constLast().value(QStringLiteral("canvasObjects")).toList()
                      == QVariantList{FrameFixture::canvasObject(3)},
              "ordinary Delta publishes its tick together with the merged Canvas objects");
    }

    {
        fixture.dense = true;
        WorldServiceClient receiver;
        receiver.setProperty("renderOnly", true);
        QList<QVariantMap> published;
        QObject::connect(&receiver, &WorldServiceClient::frameChanged,
                         [&]() { published.append(receiver.frame().toMap()); });
        receiver.start();
        check(waitUntil([&]() { return receiver.status() == WorldServiceClient::Ready; }, 3000)
                  && published.size() == 1
                  && published.constFirst().contains(QStringLiteral("starPoints")),
              "empty native Snapshot still publishes a native Frame");
        const QByteArray newestPoints(48, '\0');
        send(QStringLiteral("RenderFrame"), 2, {FrameFixture::canvasObject(2)}, QByteArray(24, '\0'));
        send(QStringLiteral("RenderFrame"), 4, {FrameFixture::canvasObject(4)}, newestPoints);
        send(QStringLiteral("RenderFrame"), 3, {FrameFixture::canvasObject(3)}, QByteArray());
        // A round trip on each connection queues the entire burst before the
        // receiver's main event loop is allowed to process any of it.
        const auto barrier = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
            QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetId"));
        sender.call(barrier, QDBus::Block, kProbeTimeoutMs);
        QDBusConnection::sessionBus().call(barrier, QDBus::Block, kProbeTimeoutMs);
        check(waitUntil([&]() { return receiver.tick() == 4; }, 3000)
                  && published.size() == 2
                  && published.constLast().value(QStringLiteral("tick")).toULongLong() == 4
                  && published.constLast().value(QStringLiteral("canvasObjects")).toList()
                      == QVariantList{FrameFixture::canvasObject(4)}
                  && published.constLast().value(QStringLiteral("starPoints")).toByteArray() == newestPoints,
              "dense burst publishes only the newest complete Frame");
    }

    sender.unregisterService(service);
    QDBusConnection::disconnectFromBus(QStringLiteral("frame-fixture"));
}

void failProbe(const char *what, const QString &detail = {})
{
    if (detail.isEmpty()) {
        std::printf("FAIL  %s\n", what);
    } else {
        std::printf("FAIL  %s: %s\n", what, detail.toLocal8Bit().constData());
    }
    ++g_failures;
    std::fflush(stdout);
}

bool isAbsentError(const QDBusMessage &reply)
{
    return reply.type() == QDBusMessage::ErrorMessage
        && reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.NameHasNoOwner");
}

QString replyDetail(const QDBusMessage &reply)
{
    if (reply.type() == QDBusMessage::ErrorMessage) {
        return QStringLiteral("%1: %2").arg(reply.errorName(), reply.errorMessage());
    }
    return QStringLiteral("unexpected reply type %1 with %2 argument(s)")
        .arg(int(reply.type()))
        .arg(reply.arguments().size());
}

struct OwnerProbe
{
    enum State { Present, Absent, Error };
    State state = Error;
    QString unique;
};

OwnerProbe probeOwner()
{
    OwnerProbe result;
    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetNameOwner"));
    message.setAutoStartService(false);
    message << QString::fromLatin1(kService);
    const QDBusMessage reply =
        QDBusConnection::sessionBus().call(message, QDBus::Block, kProbeTimeoutMs);
    if (isAbsentError(reply)) {
        result.state = OwnerProbe::Absent;
        return result;
    }
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1) {
        failProbe("service owner probe failed", replyDetail(reply));
        return result;
    }
    const QVariant raw = reply.arguments().first();
    if (raw.metaType().id() != QMetaType::QString) {
        failProbe("service owner probe returned a malformed owner");
        return result;
    }
    const QString owner = raw.toString();
    if (!owner.startsWith(QLatin1Char(':'))) {
        failProbe("service owner probe returned a non-unique owner", owner);
        return result;
    }
    result.state = OwnerProbe::Present;
    result.unique = owner;
    return result;
}

QVariantMap serviceSnapshot()
{
    const OwnerProbe owner = probeOwner();
    if (owner.state != OwnerProbe::Present) {
        return {};
    }
    QDBusMessage message = QDBusMessage::createMethodCall(
        owner.unique, QString::fromLatin1(kPath), QString::fromLatin1(kInterface),
        QStringLiteral("Snapshot"));
    message.setAutoStartService(false);
    const QDBusMessage reply =
        QDBusConnection::sessionBus().call(message, QDBus::Block, kProbeTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        if (!isAbsentError(reply)) {
            failProbe("service Snapshot probe failed", replyDetail(reply));
        }
        return {};
    }
    if (reply.arguments().size() != 1) {
        failProbe("service Snapshot probe returned a malformed reply", replyDetail(reply));
        return {};
    }
    return gc::decodeObjectMap(reply.arguments().first());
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
    const OwnerProbe owner = probeOwner();
    if (owner.state != OwnerProbe::Present) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    QDBusMessage message = QDBusMessage::createMethodCall(
        owner.unique, QString::fromLatin1(kPath), QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Get"));
    message.setAutoStartService(false);
    message << QString::fromLatin1(kInterface) << QStringLiteral("speed");
    const QDBusMessage reply =
        QDBusConnection::sessionBus().call(message, QDBus::Block, kProbeTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        if (!isAbsentError(reply)) {
            failProbe("service speed probe failed", replyDetail(reply));
        }
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (reply.arguments().size() != 1) {
        failProbe("service speed probe returned a malformed reply", replyDetail(reply));
        return std::numeric_limits<double>::quiet_NaN();
    }
    QVariant value = reply.arguments().first();
    if (value.canConvert<QDBusVariant>()) {
        value = value.value<QDBusVariant>().variant();
    }
    bool ok = false;
    const double speed = value.toDouble(&ok);
    if (!ok) {
        failProbe("service speed probe returned a malformed value");
        return std::numeric_limits<double>::quiet_NaN();
    }
    return speed;
}

qint64 servicePid()
{
    const OwnerProbe owner = probeOwner();
    if (owner.state == OwnerProbe::Absent) {
        return -1;
    }
    if (owner.state != OwnerProbe::Present) {
        // Error already failed the test; return a non-negative sentinel so
        // "no owner" assertions cannot false-pass.
        return 0;
    }
    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetConnectionUnixProcessID"));
    message.setAutoStartService(false);
    message << owner.unique;
    const QDBusMessage reply =
        QDBusConnection::sessionBus().call(message, QDBus::Block, kProbeTimeoutMs);
    if (isAbsentError(reply)) {
        return -1;
    }
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1) {
        failProbe("service PID probe failed", replyDetail(reply));
        return 0;
    }
    const QVariant raw = reply.arguments().first();
    if (raw.metaType().id() != QMetaType::UInt) {
        failProbe("service PID probe returned a malformed PID");
        return 0;
    }
    bool ok = false;
    const uint pid = raw.toUInt(&ok);
    if (!ok || pid == 0) {
        failProbe("service PID probe returned a malformed PID");
        return 0;
    }
    return qint64(pid);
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

QVariantMap outputSpec(const char *id, double x, double y, double width, double height,
                       double dpr = 1.0)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromLatin1(id));
    map.insert(QStringLiteral("x"), x);
    map.insert(QStringLiteral("y"), y);
    map.insert(QStringLiteral("width"), width);
    map.insert(QStringLiteral("height"), height);
    map.insert(QStringLiteral("dpr"), dpr);
    map.insert(QStringLiteral("enabled"), true);
    return map;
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
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication app(argc, argv);
    checkFrameHandoff();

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

    // #22: a live source change (output disabled/enabled) must update the
    // service's Snapshot views through RefreshTopology without regenerating
    // the World (same seed, tick/motion continues).
    const qulonglong refreshSeed = snap.value(QStringLiteral("seed")).toULongLong();
    const qulonglong refreshTick = snap.value(QStringLiteral("tick")).toULongLong();
    const QVariantList singleOutput = {
        outputSpec("HDMI-A-1", 0.0, 0.0, 480.0, 320.0, 1.0),
    };
    topologySource.setOutputs(singleOutput);
    check(waitUntil([&]() {
              const QVariantList current = viewList(serviceSnapshot());
              return current.size() == 1
                  && current.at(0).toMap().value(QStringLiteral("id")).toString()
                      == QStringLiteral("HDMI-A-1");
          }, 5000),
          "client source change refreshed Snapshot views to one output");
    const QVariantMap afterDisable = serviceSnapshot();
    check(afterDisable.value(QStringLiteral("seed")).toULongLong() == refreshSeed,
          "topology refresh preserved the World seed");
    check(waitUntil([&]() {
              return serviceSnapshot().value(QStringLiteral("tick")).toULongLong() > refreshTick;
          }, 5000),
          "topology refresh preserved World continuity (tick still advances)");
    topologySource.setOutputs(topologyInput);
    check(waitUntil([&]() { return viewList(serviceSnapshot()).size() == 3; }, 5000)
              && viewsMatchClient(viewList(serviceSnapshot())),
          "client source restore refreshed Snapshot views back to the union");

    // A stopped client is silent: changing its source must not touch the
    // running service.
    {
        JsonTopologySource stoppedSource;
        stoppedSource.setOutputs({outputSpec("STOPPED-A", 0.0, 0.0, 640.0, 480.0, 1.0)});
        WorldServiceClient stoppedClient;
        stoppedClient.setTopologySource(&stoppedSource);
        stoppedClient.start();
        check(waitUntil([&]() { return stoppedClient.status() == WorldServiceClient::Ready; }, 5000),
              "secondary client joined the running World");
        stoppedClient.stop();
        const QVariantMap beforeStopChange = serviceSnapshot();
        const QVariantList beforeStopViews = viewList(beforeStopChange);
        const qulonglong beforeStopTick =
            beforeStopChange.value(QStringLiteral("tick")).toULongLong();
        stoppedSource.setOutputs({outputSpec("STOPPED-B", 0.0, 0.0, 800.0, 600.0, 1.0)});
        check(waitUntil([&]() {
                  const QVariantMap current = serviceSnapshot();
                  return current.value(QStringLiteral("tick")).toULongLong() > beforeStopTick + 1
                      && viewList(current) == beforeStopViews;
              }, 5000),
              "stopped client source change left service views unchanged while ticks advanced");
    }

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
    const QVariantMap initialFrame = renderer.frame().toMap();
    check(initialFrame.value(QStringLiteral("tick")).toULongLong() == renderer.tick()
              && initialFrame.value(QStringLiteral("canvasObjects")).toList() == renderer.sceneObjects()
              && initialFrame.value(QStringLiteral("starPoints")).toByteArray() == renderer.starPoints()
              && initialFrame.contains(QStringLiteral("starPoints")),
          "the wallpaper Snapshot publishes one coherent native Frame");
    const auto renderTick = renderer.tick();
    check(waitUntil([&]() { return renderer.tick() > renderTick; }, 10000)
              && renderer.nativeStars() && !renderer.starPoints().isEmpty()
              && renderer.sceneObjects().size() < client.objects().size(),
          "the wallpaper receives live native points and the smaller Canvas scene");
    const QVariantMap liveFrame = renderer.frame().toMap();
    check(liveFrame.value(QStringLiteral("tick")).toULongLong() == renderer.tick()
              && liveFrame.value(QStringLiteral("canvasObjects")).toList() == renderer.sceneObjects()
              && liveFrame.value(QStringLiteral("starPoints")).toByteArray() == renderer.starPoints(),
          "the live wallpaper Frame joins the Canvas scene, native points and tick");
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

    // Removing the containment that performed the first SetTopology must not
    // kill live topology refresh: a secondary containment on the same existing
    // owner shares the process screen list and D-Bus unique sender.
    {
        JsonTopologySource survivorSource;
        survivorSource.setOutputs(topologyInput);
        WorldServiceClient survivor;
        survivor.setTopologySource(&survivorSource);
        survivor.start();
        check(waitUntil([&]() { return survivor.status() == WorldServiceClient::Ready; }, 5000),
              "secondary containment joined the existing replacement owner");
        client.stop();
        const QVariantMap beforeSurvivor = serviceSnapshot();
        const qulonglong survivorSeed =
            beforeSurvivor.value(QStringLiteral("seed")).toULongLong();
        survivorSource.setOutputs(singleOutput);
        check(waitUntil([&]() {
                  const QVariantList current = viewList(serviceSnapshot());
                  return current.size() == 1
                      && current.at(0).toMap().value(QStringLiteral("id")).toString()
                          == QStringLiteral("HDMI-A-1");
              }, 5000),
              "surviving containment refreshed topology after initial containment removal");
        check(serviceSnapshot().value(QStringLiteral("seed")).toULongLong() == survivorSeed,
              "survivor refresh preserved the same World seed");
        survivor.stop();
    }

    // Owner loss must not let a topology source change activate a new service:
    // RefreshTopology is only attempted against a live owner.
    client.start();
    check(waitUntil([&]() { return client.status() == WorldServiceClient::Ready; }, 5000),
          "original client rejoined the replacement owner to observe owner loss");
    check(secondPid > 0 && ::kill(pid_t(secondPid), SIGKILL) == 0,
          "killed the second owner");
    check(waitUntil([&]() { return client.status() != WorldServiceClient::Ready; }, 5000),
          "client observed second owner loss");
    topologySource.setOutputs(singleOutput);
    const bool reactivated = waitUntil([&]() { return servicePid() >= 0; }, 1000);
    check(!reactivated, "source change after owner loss did not activate a service");
    check(client.status() != WorldServiceClient::Ready,
          "client stayed disconnected after source change");
    client.stop();

    // Cold activation: a source change synchronously immediately after start()
    // (before any event loop turn) must survive owner acquisition and leave the
    // service at the newer topology B, not the initial SetTopology(A).
    {
        check(servicePid() < 0, "no service owner before cold-activation refresh check");
        JsonTopologySource coldSource;
        coldSource.setOutputs({outputSpec("COLD-A", 0.0, 0.0, 320.0, 240.0, 1.0)});
        WorldServiceClient coldClient;
        coldClient.setTopologySource(&coldSource);
        coldClient.start();
        coldSource.setOutputs({outputSpec("COLD-B", 0.0, 0.0, 640.0, 480.0, 1.0)});
        check(waitUntil([&]() { return coldClient.status() == WorldServiceClient::Ready; }, 10000),
              "cold-activated client became Ready after immediate source change");
        const qint64 coldPid = servicePid();
        const QVariantList coldViews = viewList(serviceSnapshot());
        check(coldViews.size() == 1
                  && coldViews.at(0).toMap().value(QStringLiteral("id")).toString()
                      == QStringLiteral("COLD-B"),
              "synchronous pre-event source change won after cold activation");
        coldClient.stop();
        if (coldPid > 0) {
            check(::kill(pid_t(coldPid), SIGKILL) == 0, "killed cold-activation owner");
        }
    }

    return g_failures == 0 ? 0 : 1;
}

#include "worldservice_activation.moc"
