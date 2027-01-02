#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusReply>
#include <QDBusVariant>
#include <QElapsedTimer>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>

// Client proof against the real WorldService (Ticket #20): the service now
// publishes live simulated state, not a single star fixture.
//
// Wire format (QtDBus): "objects" arrives as variant holding av (array of
// variants), each element a variant holding a{sv}. Nested array/map content
// stays QDBusArgument and must be streamed explicitly.
static QVariantList decodeObjects(const QVariant &v)
{
    QVariantList out;
    const QDBusArgument outer = v.value<QDBusArgument>();
    outer.beginArray();
    while (!outer.atEnd()) {
        QDBusVariant wrap;
        outer >> wrap;
        const QDBusArgument inner = wrap.variant().value<QDBusArgument>();
        QVariantMap m;
        inner >> m;
        out.append(m);
    }
    outer.endArray();
    return out;
}

static QDBusMessage makeCall(const char *method, const QVariant &arg = {})
{
    auto message = QDBusMessage::createMethodCall(
        QStringLiteral("org.nachotek.GalacticChaos.WorldService"),
        QStringLiteral("/org/nachotek/GalacticChaos/World"),
        QStringLiteral("org.nachotek.GalacticChaos.World1"), QString::fromLatin1(method));
    if (arg.isValid())
        message << arg;
    return message;
}

static QVariantMap replyValueOrDie(const QDBusReply<QVariantMap> &reply, const char *method)
{
    if (!reply.isValid()) {
        std::cerr << method << ": " << reply.error().message().toStdString() << '\n';
        std::exit(1);
    }
    return reply.value();
}

static QVariantMap call(const char *method, const QVariant &arg = {})
{
    const QDBusReply<QVariantMap> reply =
        QDBusConnection::sessionBus().call(makeCall(method, arg));
    return replyValueOrDie(reply, method);
}

static QVariantMap makeView(const char *id, double x, double y, double w, double h,
                            double dpr = 1.0)
{
    QVariantMap view;
    view.insert(QStringLiteral("id"), QString::fromLatin1(id));
    view.insert(QStringLiteral("x"), x);
    view.insert(QStringLiteral("y"), y);
    view.insert(QStringLiteral("w"), w);
    view.insert(QStringLiteral("h"), h);
    view.insert(QStringLiteral("dpr"), dpr);
    return view;
}

static QVariantList snapshotViews(const QVariantMap &raw)
{
    const QVariant value = raw.value(QStringLiteral("views"));
    if (value.metaType().id() == qMetaTypeId<QDBusArgument>())
        return decodeObjects(value);
    return value.toList();
}

static QStringList viewIds(const QVariantList &views)
{
    QStringList ids;
    for (const QVariant &entry : views)
        ids << entry.toMap().value(QStringLiteral("id")).toString();
    return ids;
}

// Calls SetTopology/RefreshTopology on a specific connection so the test can
// exercise the service's real unique-sender restriction.
static bool topologyCall(const QDBusConnection &bus, const char *method,
                         const QVariantList &views, bool *ok, QString *error)
{
    QDBusMessage message = makeCall(method);
    message << QVariant::fromValue(views);
    const QDBusMessage reply = bus.call(message, QDBus::Block, 5000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        *ok = false;
        *error = reply.errorMessage().isEmpty() ? QStringLiteral("no reply") : reply.errorMessage();
        return false;
    }
    *ok = true;
    error->clear();
    return reply.arguments().first().toBool();
}

static bool waitForTickAbove(qulonglong baseline, qulonglong *lastTick, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        const qulonglong tick = call("Snapshot").value(QStringLiteral("tick")).toULongLong();
        if (lastTick)
            *lastTick = tick;
        if (tick > baseline)
            return true;
        QThread::msleep(20);
    }
    return false;
}

static bool busNameHasOwner(const QString &name)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("NameHasOwner"));
    message << name;
    const QDBusMessage reply =
        QDBusConnection::sessionBus().call(message, QDBus::Block, 5000);
    return reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()
        && reply.arguments().first().toBool();
}

static bool waitForBusNameGone(const QString &name, int timeoutMs = 2000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (!busNameHasOwner(name))
            return true;
        QThread::msleep(10);
    }
    return !busNameHasOwner(name);
}

struct CheckCounter {
    int failures = 0;
    void check(bool condition, const QString &what)
    {
        std::printf("%s %s\n", condition ? "PASS" : "FAIL", what.toLocal8Bit().constData());
        if (!condition)
            ++failures;
    }
};

static bool viewsAre(const QVariantMap &snapshot, const QStringList &ids)
{
    return viewIds(snapshotViews(snapshot)) == ids;
}

struct Snapshot {
    qulonglong tick = 0;
    QVariantList objects;
    QMap<QString, QVariantMap> byId;
};

static QString idsText(const QSet<QString> &ids)
{
    if (ids.isEmpty())
        return QStringLiteral("<none>");
    QStringList list = ids.values();
    std::sort(list.begin(), list.end());
    return list.join(QLatin1Char(','));
}

static QSet<QString> idsOf(const Snapshot &snapshot)
{
    QSet<QString> ids;
    for (auto it = snapshot.byId.cbegin(); it != snapshot.byId.cend(); ++it)
        ids.insert(it.key());
    return ids;
}

static bool validateSnapshot(const QVariantMap &raw, Snapshot *out, const char *label,
                             QString *error)
{
    const qulonglong tick = raw.value(QStringLiteral("tick")).toULongLong();
    const QVariantList objects = decodeObjects(raw.value(QStringLiteral("objects")));
    if (objects.isEmpty()) {
        *error = QStringLiteral("%1: Snapshot tick=%2 returned no objects")
                     .arg(QString::fromLatin1(label))
                     .arg(tick);
        return false;
    }
    QMap<QString, QVariantMap> byId;
    QSet<QString> duplicates;
    for (int i = 0; i < objects.size(); ++i) {
        const QVariantMap object = objects.at(i).toMap();
        const QString id = object.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            *error = QStringLiteral("%1: Snapshot tick=%2 object index=%3 has an empty id")
                         .arg(QString::fromLatin1(label))
                         .arg(tick)
                         .arg(i);
            return false;
        }
        if (byId.contains(id))
            duplicates.insert(id);
        else
            byId.insert(id, object);
        bool xOk = false;
        bool yOk = false;
        const double x = object.value(QStringLiteral("x")).toDouble(&xOk);
        const double y = object.value(QStringLiteral("y")).toDouble(&yOk);
        if (!xOk || !yOk || !std::isfinite(x) || !std::isfinite(y)) {
            *error = QStringLiteral("%1: Snapshot tick=%2 object id=%3 has invalid x/y "
                                    "xOk=%4 yOk=%5")
                         .arg(QString::fromLatin1(label))
                         .arg(tick)
                         .arg(id)
                         .arg(xOk ? 1 : 0)
                         .arg(yOk ? 1 : 0);
            return false;
        }
    }
    if (!duplicates.isEmpty()) {
        *error = QStringLiteral("%1: Snapshot tick=%2 returned duplicate ids=[%3] count=%4")
                     .arg(QString::fromLatin1(label))
                     .arg(tick)
                     .arg(idsText(duplicates))
                     .arg(objects.size());
        return false;
    }
    out->tick = tick;
    out->objects = objects;
    out->byId = byId;
    return true;
}

static Snapshot parseSnapshotOrDie(const QVariantMap &raw, const char *label)
{
    Snapshot snapshot;
    QString error;
    if (!validateSnapshot(raw, &snapshot, label, &error)) {
        std::cerr << error.toStdString() << '\n';
        std::exit(1);
    }
    return snapshot;
}

static Snapshot snapshotOrDie(const char *label)
{
    return parseSnapshotOrDie(call("Snapshot"), label);
}

struct ReplayStats {
    QSet<QString> added;
    QSet<QString> removed;
    qulonglong queryFrom = 0;
    qulonglong queryTo = 0;
};

// Replay QueryDelta from the first snapshot's tick through exactly the second
// snapshot's tick. The service may publish newer frames before the query is
// made, so deltas after second.tick must be ignored, and the replayed ID set
// must match the second snapshot's ID set exactly.
static bool replayThroughSecondSnapshot(const Snapshot &first, const Snapshot &second,
                                        ReplayStats *stats, QString *error)
{
    if (second.tick <= first.tick) {
        *error = QStringLiteral("replay needs advancing snapshots firstTick=%1 secondTick=%2")
                     .arg(first.tick)
                     .arg(second.tick);
        return false;
    }

    // Wait for at least one publication after the second snapshot so this
    // comparison always exercises filtering deltas beyond second.tick.
    QElapsedTimer wait;
    wait.start();
    qulonglong latest = second.tick;
    while (wait.elapsed() < 5000) {
        latest = call("Snapshot").value(QStringLiteral("tick")).toULongLong();
        if (latest > second.tick)
            break;
        QThread::msleep(50);
    }
    if (latest <= second.tick) {
        *error = QStringLiteral("no publication after second snapshot firstTick=%1 "
                                "secondTick=%2 latestTick=%3")
                     .arg(first.tick)
                     .arg(second.tick)
                     .arg(latest);
        return false;
    }

    const QVariantMap reply = call("QueryDelta", QVariant::fromValue(first.tick));
    const qulonglong from = reply.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong to = reply.value(QStringLiteral("toTick")).toULongLong();
    stats->queryFrom = from;
    stats->queryTo = to;
    if (from > first.tick || to < second.tick) {
        *error = QStringLiteral("QueryDelta gap firstTick=%1 secondTick=%2 queryFrom=%3 "
                                "queryTo=%4")
                     .arg(first.tick)
                     .arg(second.tick)
                     .arg(from)
                     .arg(to);
        return false;
    }
    if (to <= second.tick) {
        *error = QStringLiteral("QueryDelta did not advance past secondTick=%1 "
                                "queryFrom=%2 queryTo=%3 latestTick=%4")
                     .arg(second.tick)
                     .arg(from)
                     .arg(to)
                     .arg(latest);
        return false;
    }

    const QVariantList deltas = decodeObjects(reply.value(QStringLiteral("deltas")));
    QSet<QString> replayed = idsOf(first);
    qulonglong lastTick = first.tick;
    qulonglong lastAppliedTick = first.tick;
    for (const QVariant &entryValue : deltas) {
        const QVariantMap entry = entryValue.toMap();
        const qulonglong deltaTick = entry.value(QStringLiteral("tick")).toULongLong();
        if (deltaTick <= lastTick) {
            *error = QStringLiteral("QueryDelta ticks not increasing lastTick=%1 "
                                    "deltaTick=%2 firstTick=%3 secondTick=%4")
                         .arg(lastTick)
                         .arg(deltaTick)
                         .arg(first.tick)
                         .arg(second.tick);
            return false;
        }
        lastTick = deltaTick;
        if (deltaTick > second.tick)
            break;
        lastAppliedTick = deltaTick;
        const QVariantList changes = decodeObjects(entry.value(QStringLiteral("objects")));
        for (const QVariant &changeValue : changes) {
            const QVariantMap change = changeValue.toMap();
            const QString id = change.value(QStringLiteral("id")).toString();
            if (id.isEmpty()) {
                *error = QStringLiteral("delta tick=%1 firstTick=%2 secondTick=%3 reported a "
                                        "change with an empty id")
                             .arg(deltaTick)
                             .arg(first.tick)
                             .arg(second.tick);
                return false;
            }
            if (change.value(QStringLiteral("removed")).toBool()) {
                if (!replayed.remove(id)) {
                    *error = QStringLiteral("delta tick=%1 firstTick=%2 secondTick=%3 applied a "
                                            "tombstone for unknown id=%4")
                                 .arg(deltaTick)
                                 .arg(first.tick)
                                 .arg(second.tick)
                                 .arg(id);
                    return false;
                }
                stats->removed.insert(id);
            } else {
                if (!replayed.contains(id))
                    stats->added.insert(id);
                replayed.insert(id);
            }
        }
    }
    if (lastAppliedTick != second.tick) {
        *error = QStringLiteral("QueryDelta did not replay exactly through secondTick=%1 "
                                "firstTick=%2 queryFrom=%3 queryTo=%4 lastAppliedTick=%5")
                     .arg(second.tick)
                     .arg(first.tick)
                     .arg(from)
                     .arg(to)
                     .arg(lastAppliedTick);
        return false;
    }

    const QSet<QString> expectedIds = idsOf(second);
    if (replayed != expectedIds) {
        const QSet<QString> missing = expectedIds - replayed;
        const QSet<QString> extra = replayed - expectedIds;
        *error = QStringLiteral("Snapshot replay ID mismatch firstTick=%1 secondTick=%2 "
                                "queryFrom=%3 queryTo=%4 missing=[%5] extra=[%6]")
                     .arg(first.tick)
                     .arg(second.tick)
                     .arg(from)
                     .arg(to)
                     .arg(idsText(missing))
                     .arg(idsText(extra));
        return false;
    }
    return true;
}

static int runRead()
{
    const Snapshot snapshot = snapshotOrDie("read");
    if (snapshot.tick == 0) {
        std::cerr << "tick did not advance from the epoch tick=0\n";
        return 1;
    }
    const QVariantMap first = snapshot.objects.first().toMap();
    const QString firstId = first.value(QStringLiteral("id")).toString();
    std::printf("%llu %d %s\n", static_cast<unsigned long long>(snapshot.tick),
                int(snapshot.objects.size()), firstId.toLocal8Bit().constData());
    return 0;
}

static int runStable()
{
    // Independent same-tick snapshots must describe the exact same ID set.
    // Send both requests asynchronously before waiting or decoding either, and
    // retry a bounded number of times only when a publication boundary falls
    // between them.
    constexpr int kStableAttempts = 8;
    qulonglong lastA = 0;
    qulonglong lastB = 0;
    for (int attempt = 0; attempt < kStableAttempts; ++attempt) {
        const QDBusConnection bus = QDBusConnection::sessionBus();
        const QDBusMessage request = makeCall("Snapshot");
        QDBusPendingCall pendingA = bus.asyncCall(request);
        QDBusPendingCall pendingB = bus.asyncCall(request);
        pendingA.waitForFinished();
        pendingB.waitForFinished();
        const QDBusReply<QVariantMap> replyA(pendingA);
        const QDBusReply<QVariantMap> replyB(pendingB);
        const Snapshot a =
            parseSnapshotOrDie(replyValueOrDie(replyA, "Snapshot"), "stable-a");
        const Snapshot b =
            parseSnapshotOrDie(replyValueOrDie(replyB, "Snapshot"), "stable-b");
        lastA = a.tick;
        lastB = b.tick;
        if (a.tick != b.tick)
            continue;
        const QSet<QString> idsA = idsOf(a);
        const QSet<QString> idsB = idsOf(b);
        if (idsA != idsB) {
            std::cerr << "same-tick snapshot IDs differ tick=" << a.tick << " missing=["
                      << idsText(idsA - idsB).toStdString() << "] extra=["
                      << idsText(idsB - idsA).toStdString() << "]\n";
            return 1;
        }
        std::printf("%d stable tick=%llu\n", int(a.byId.size()),
                    static_cast<unsigned long long>(a.tick));
        return 0;
    }
    std::cerr << "could not obtain two independent snapshots at the same tick attempts="
              << kStableAttempts << " lastTicks=" << lastA << "," << lastB << '\n';
    return 1;
}

static int runDelta()
{
    const Snapshot snapshot = snapshotOrDie("delta");
    const qulonglong tick = snapshot.tick;
    if (tick == 0) {
        std::cerr << "tick did not advance from epoch tick=0\n";
        return 1;
    }
    // Catch-up from the current cursor: fromTick must not exceed it and the
    // reply must reach at least the Snapshot tick.
    const qulonglong cursor = tick - 1;
    const QVariantMap d = call("QueryDelta", QVariant::fromValue(cursor));
    const qulonglong from = d.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong to = d.value(QStringLiteral("toTick")).toULongLong();
    const QVariantList deltas = decodeObjects(d.value(QStringLiteral("deltas")));
    qulonglong firstDeltaTick = 0;
    qulonglong lastDeltaTick = 0;
    qulonglong previousTick = 0;
    bool ticksAscending = true;
    for (int i = 0; i < deltas.size(); ++i) {
        const qulonglong deltaTick =
            deltas.at(i).toMap().value(QStringLiteral("tick")).toULongLong();
        if (i == 0)
            firstDeltaTick = deltaTick;
        else if (deltaTick <= previousTick)
            ticksAscending = false;
        previousTick = deltaTick;
        lastDeltaTick = deltaTick;
    }
    if (from > cursor || to < tick || deltas.isEmpty() || firstDeltaTick != tick
        || lastDeltaTick != to || !ticksAscending) {
        std::cerr << "QueryDelta did not replay from the cursor to the advertised tick "
                  << "snapshotTick=" << tick << " cursor=" << cursor << " fromTick=" << from
                  << " toTick=" << to << " deltas=" << deltas.size()
                  << " firstDeltaTick=" << firstDeltaTick
                  << " lastDeltaTick=" << lastDeltaTick
                  << " ascending=" << (ticksAscending ? 1 : 0) << '\n';
        return 1;
    }
    // A future cursor is an epoch mismatch: toTick must fall behind it so a
    // conforming client falls back to a Snapshot.
    const qulonglong future = tick + 1000000ULL;
    const QVariantMap f = call("QueryDelta", QVariant::fromValue(future));
    const qulonglong futureFrom = f.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong futureTo = f.value(QStringLiteral("toTick")).toULongLong();
    if (futureTo >= future) {
        std::cerr << "future cursor was not signalled as a gap cursor=" << future
                  << " fromTick=" << futureFrom << " toTick=" << futureTo
                  << " snapshotTick=" << tick << '\n';
        return 1;
    }
    std::printf("delta cursor=%llu from=%llu to=%llu covered=1 fallback=1 futureTo=%llu\n",
                static_cast<unsigned long long>(cursor),
                static_cast<unsigned long long>(from), static_cast<unsigned long long>(to),
                static_cast<unsigned long long>(futureTo));
    return 0;
}

static int runMotion()
{
    const Snapshot first = snapshotOrDie("motion-first");
    const qulonglong target = first.tick + 24;
    Snapshot second;
    qulonglong lastTick = first.tick;
    bool advanced = false;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 10000) {
        Snapshot candidate = snapshotOrDie("motion-wait");
        lastTick = candidate.tick;
        if (candidate.tick >= target) {
            second = candidate;
            advanced = true;
            break;
        }
        QThread::msleep(50);
    }
    if (!advanced) {
        std::cerr << "tick did not advance during the observation window firstTick="
                  << first.tick << " targetTick=" << target << " lastTick=" << lastTick
                  << " elapsedMs=" << timer.elapsed() << '\n';
        return 1;
    }

    ReplayStats stats;
    QString error;
    if (!replayThroughSecondSnapshot(first, second, &stats, &error)) {
        std::cerr << "motion replay failed: " << error.toStdString() << '\n';
        return 1;
    }

    int shared = 0;
    int moved = 0;
    for (auto it = first.byId.cbegin(); it != first.byId.cend(); ++it) {
        const auto after = second.byId.constFind(it.key());
        if (after == second.byId.cend())
            continue;
        ++shared;
        const QVariantMap &before = it.value();
        if (before.value(QStringLiteral("x")).toDouble()
                != after->value(QStringLiteral("x")).toDouble()
            || before.value(QStringLiteral("y")).toDouble()
                != after->value(QStringLiteral("y")).toDouble()) {
            ++moved;
        }
    }
    if (moved == 0) {
        std::cerr << "no shared object moved firstTick=" << first.tick
                  << " secondTick=" << second.tick << " shared=" << shared
                  << " added=[" << idsText(stats.added).toStdString() << "] removed=["
                  << idsText(stats.removed).toStdString() << "]\n";
        return 1;
    }
    std::printf("motion tick %llu -> %llu query=%llu..%llu moved=%d shared=%d objects=%d "
                "added=%d removed=%d\n",
                static_cast<unsigned long long>(first.tick),
                static_cast<unsigned long long>(second.tick),
                static_cast<unsigned long long>(stats.queryFrom),
                static_cast<unsigned long long>(stats.queryTo), moved, shared,
                int(second.objects.size()), int(stats.added.size()), int(stats.removed.size()));
    return 0;
}

static int runLifecycle(const QStringList &args)
{
    if (args.size() < 3) {
        std::cerr << "usage: lifecycle <targetTick> <add|remove> <id> [<id>...]\n";
        return 2;
    }
    bool ok = false;
    const qulonglong targetTick = args.at(0).toULongLong(&ok);
    if (!ok || targetTick == 0) {
        std::cerr << "lifecycle targetTick is invalid: " << args.at(0).toStdString() << '\n';
        return 2;
    }
    const QString op = args.at(1);
    if (op != QLatin1String("add") && op != QLatin1String("remove")) {
        std::cerr << "lifecycle operation must be add or remove: " << op.toStdString() << '\n';
        return 2;
    }
    const bool additions = op == QLatin1String("add");
    QSet<QString> expected;
    for (int i = 2; i < args.size(); ++i) {
        const QString id = args.at(i);
        if (id.isEmpty() || expected.contains(id)) {
            std::cerr << "lifecycle expected id is empty or duplicated: "
                      << id.toStdString() << '\n';
            return 2;
        }
        expected.insert(id);
    }

    Snapshot pre;
    Snapshot post;
    bool havePre = false;
    bool crossed = false;
    qulonglong lastTick = 0;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 20000) {
        const Snapshot current = snapshotOrDie("lifecycle-poll");
        lastTick = current.tick;
        if (current.tick < targetTick) {
            pre = current;
            havePre = true;
        } else {
            if (!havePre) {
                std::cerr << "lifecycle " << op.toStdString()
                          << " started after targetTick=" << targetTick
                          << " snapshotTick=" << current.tick
                          << " ids=[" << idsText(expected).toStdString() << "]\n";
                return 1;
            }
            post = current;
            crossed = true;
            break;
        }
        QThread::msleep(50);
    }
    if (!crossed) {
        std::cerr << "lifecycle " << op.toStdString() << " timed out targetTick=" << targetTick
                  << " lastTick=" << lastTick
                  << " ids=[" << idsText(expected).toStdString() << "]\n";
        return 1;
    }

    QSet<QString> wrongBefore;
    QSet<QString> wrongAfter;
    for (const QString &id : expected) {
        const bool inPre = pre.byId.contains(id);
        const bool inPost = post.byId.contains(id);
        if (additions ? inPre : !inPre)
            wrongBefore.insert(id);
        if (additions ? !inPost : inPost)
            wrongAfter.insert(id);
    }
    if (!wrongBefore.isEmpty() || !wrongAfter.isEmpty()) {
        std::cerr << "lifecycle " << op.toStdString() << " membership mismatch targetTick="
                  << targetTick << " preTick=" << pre.tick << " postTick=" << post.tick
                  << " preMismatch=[" << idsText(wrongBefore).toStdString()
                  << "] postMismatch=[" << idsText(wrongAfter).toStdString() << "]\n";
        return 1;
    }

    ReplayStats stats;
    QString error;
    if (!replayThroughSecondSnapshot(pre, post, &stats, &error)) {
        std::cerr << "lifecycle " << op.toStdString() << " replay failed targetTick="
                  << targetTick << " preTick=" << pre.tick << " postTick=" << post.tick
                  << ": " << error.toStdString() << '\n';
        return 1;
    }

    const QSet<QString> &observed = additions ? stats.added : stats.removed;
    const QSet<QString> missing = expected - observed;
    if (!missing.isEmpty()) {
        std::cerr << "lifecycle " << op.toStdString() << " replay omitted "
                  << (additions ? "additions" : "tombstones") << " targetTick=" << targetTick
                  << " preTick=" << pre.tick << " postTick=" << post.tick
                  << " queryFrom=" << stats.queryFrom << " queryTo=" << stats.queryTo
                  << " missing=[" << idsText(missing).toStdString() << "]\n";
        return 1;
    }

    std::printf("lifecycle %s targetTick=%llu preTick=%llu postTick=%llu query=%llu..%llu "
                "ids=[%s] added=%d removed=%d\n",
                op.toLocal8Bit().constData(), static_cast<unsigned long long>(targetTick),
                static_cast<unsigned long long>(pre.tick),
                static_cast<unsigned long long>(post.tick),
                static_cast<unsigned long long>(stats.queryFrom),
                static_cast<unsigned long long>(stats.queryTo),
                idsText(expected).toLocal8Bit().constData(), int(stats.added.size()),
                int(stats.removed.size()));
    return 0;
}

static int runTopologyRefresh()
{
    CheckCounter checks;
    const QStringList twoIds = {QStringLiteral("DP-1"), QStringLiteral("DP-2")};
    const QVariantList two = {
        makeView("DP-1", 0, 0, 1920, 1080),
        makeView("DP-2", 1920, 0, 1920, 1080),
    };
    const QVariantList one = {makeView("DP-1", 0, 0, 1280, 800)};
    QVariantMap missingField = makeView("broken", 0, 0, 800, 600);
    missingField.remove(QStringLiteral("h"));
    const QVariantList partial = {
        makeView("DP-1", 0, 0, 1920, 1080),
        missingField,
    };
    QVariantMap nanView = makeView("DP-1", 0, 0, 1920, 1080);
    nanView.insert(QStringLiteral("x"), std::numeric_limits<double>::quiet_NaN());
    const QVariantList nonFinite = {nanView};
    const QVariantList duplicate = {
        makeView("DP-1", 0, 0, 1920, 1080),
        makeView("DP-1", 1920, 0, 1920, 1080),
    };

    std::optional<QDBusConnection> writer(
        QDBusConnection::connectToBus(QDBusConnection::SessionBus,
                                      QStringLiteral("topology-writer-a")));
    std::optional<QDBusConnection> intruder(
        QDBusConnection::connectToBus(QDBusConnection::SessionBus,
                                      QStringLiteral("topology-intruder")));
    if (!writer->isConnected() || !intruder->isConnected()) {
        std::cerr << "could not open named test connections\n";
        return 1;
    }
    const QString originalWriterName = writer->baseService();

    bool ok = false;
    QString error;
    const bool firstSet = topologyCall(*writer, "SetTopology", two, &ok, &error);
    checks.check(ok && firstSet,
                 QStringLiteral("first writer SetTopology accepted: %1").arg(error));
    checks.check(viewsAre(call("Snapshot"), twoIds),
                 QStringLiteral("initial Snapshot views are the two supplied outputs"));

    qulonglong runningTick = 0;
    const bool running = waitForTickAbove(0, &runningTick);
    checks.check(running,
                 QStringLiteral("World is running before refresh (tick=%1)").arg(runningTick));
    const QVariantMap before = call("Snapshot");
    const qulonglong beforeTick = before.value(QStringLiteral("tick")).toULongLong();
    const qulonglong beforeSeed = before.value(QStringLiteral("seed")).toULongLong();
    qulonglong advancedPriorTick = 0;
    const bool advancedPrior = waitForTickAbove(beforeTick, &advancedPriorTick);
    checks.check(advancedPrior,
                 QStringLiteral("World tick advanced before refresh (%1 -> %2)")
                     .arg(beforeTick)
                     .arg(advancedPriorTick));

    const bool refreshed = topologyCall(*writer, "RefreshTopology", one, &ok, &error);
    checks.check(ok && refreshed,
                 QStringLiteral("first writer RefreshTopology accepted: %1").arg(error));
    const QVariantMap after = call("Snapshot");
    const QVariantList afterViews = snapshotViews(after);
    checks.check(viewIds(afterViews) == QStringList({QStringLiteral("DP-1")})
                     && afterViews.size() == 1
                     && afterViews.first().toMap().value(QStringLiteral("w")).toDouble()
                         == 1280.0
                     && afterViews.first().toMap().value(QStringLiteral("h")).toDouble()
                         == 800.0,
                 QStringLiteral("RefreshTopology atomically replaced Snapshot views"));
    checks.check(after.value(QStringLiteral("seed")).toULongLong() == beforeSeed,
                 QStringLiteral("refresh preserved the World seed"));
    const qulonglong afterTick = after.value(QStringLiteral("tick")).toULongLong();
    checks.check(afterTick >= advancedPriorTick,
                 QStringLiteral("immediate post-refresh tick did not roll back (%1 -> %2)")
                     .arg(advancedPriorTick)
                     .arg(afterTick));
    const QVariantMap history = call("QueryDelta", QVariant::fromValue(beforeTick));
    const qulonglong historyFrom = history.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong historyTo = history.value(QStringLiteral("toTick")).toULongLong();
    const QVariantList historyDeltas = decodeObjects(history.value(QStringLiteral("deltas")));
    bool historyHasObjects = false;
    for (const QVariant &entry : historyDeltas) {
        if (!decodeObjects(entry.toMap().value(QStringLiteral("objects"))).isEmpty()) {
            historyHasObjects = true;
            break;
        }
    }
    checks.check(historyFrom <= beforeTick && historyTo >= afterTick && historyHasObjects,
                 QStringLiteral("QueryDelta history retained across refresh (cursor=%1 from=%2 "
                                "to=%3 deltas=%4 after=%5)")
                     .arg(beforeTick)
                     .arg(historyFrom)
                     .arg(historyTo)
                     .arg(int(historyDeltas.size()))
                     .arg(afterTick));
    const QVariantList beforeObjects = decodeObjects(before.value(QStringLiteral("objects")));
    const QVariantList afterObjects = decodeObjects(after.value(QStringLiteral("objects")));
    const QString anchorId = beforeObjects.isEmpty()
        ? QString()
        : beforeObjects.first().toMap().value(QStringLiteral("id")).toString();
    bool retainedObject = false;
    for (const QVariant &entry : afterObjects) {
        if (entry.toMap().value(QStringLiteral("id")).toString() == anchorId) {
            retainedObject = true;
            break;
        }
    }
    checks.check(!anchorId.isEmpty() && retainedObject,
                 QStringLiteral("post-refresh Snapshot retained object %1").arg(anchorId));

    const bool restored = topologyCall(*writer, "RefreshTopology", two, &ok, &error);
    checks.check(ok && restored,
                 QStringLiteral("first writer can refresh back to two outputs: %1").arg(error));
    checks.check(viewsAre(call("Snapshot"), twoIds),
                 QStringLiteral("Snapshot views returned to two outputs"));

    const bool intruderRefresh = topologyCall(*intruder, "RefreshTopology", one, &ok, &error);
    checks.check(ok && !intruderRefresh,
                 QStringLiteral("separate D-Bus sender RefreshTopology rejected: %1").arg(error));
    const bool intruderSet = topologyCall(*intruder, "SetTopology", one, &ok, &error);
    checks.check(ok && !intruderSet,
                 QStringLiteral("separate D-Bus sender SetTopology rejected: %1").arg(error));
    const bool repeatedSet = topologyCall(*writer, "SetTopology", one, &ok, &error);
    checks.check(ok && !repeatedSet,
                 QStringLiteral("repeated SetTopology still returns false: %1").arg(error));

    const QList<QPair<QString, QVariantList>> invalid = {
        {QStringLiteral("empty"), QVariantList{}},
        {QStringLiteral("partial"), partial},
        {QStringLiteral("nonfinite"), nonFinite},
        {QStringLiteral("duplicate"), duplicate},
    };
    for (const auto &entry : invalid) {
        const bool accepted = topologyCall(*writer, "RefreshTopology", entry.second, &ok, &error);
        checks.check(ok && !accepted,
                     QStringLiteral("RefreshTopology rejected %1 topology: %2")
                         .arg(entry.first, error));
    }
    checks.check(viewsAre(call("Snapshot"), twoIds),
                 QStringLiteral("rejected refreshes never changed the views"));

    // No transfer: drop the writer's connection reference and wait until the
    // bus daemon confirms its unique name is gone before testing another
    // sender and a reconnected writer (new unique name).
    writer.reset();
    QDBusConnection::disconnectFromBus(QStringLiteral("topology-writer-a"));
    checks.check(waitForBusNameGone(originalWriterName),
                 QStringLiteral("original writer unique name left the bus (%1)")
                     .arg(originalWriterName));
    const bool afterDisconnectIntruder =
        topologyCall(*intruder, "RefreshTopology", one, &ok, &error);
    checks.check(ok && !afterDisconnectIntruder,
                 QStringLiteral("separate sender rejected after writer disconnect: %1").arg(error));
    writer.emplace(QDBusConnection::connectToBus(QDBusConnection::SessionBus,
                                                  QStringLiteral("topology-writer-a")));
    checks.check(writer->isConnected() && writer->baseService() != originalWriterName,
                 QStringLiteral("reconnected writer has a new unique name (%1 -> %2)")
                     .arg(originalWriterName, writer->baseService()));
    const bool reconnectedRefresh = topologyCall(*writer, "RefreshTopology", one, &ok, &error);
    checks.check(ok && !reconnectedRefresh,
                 QStringLiteral("reconnected original writer rejected (no transfer): %1").arg(error));
    const bool reconnectedSet = topologyCall(*writer, "SetTopology", one, &ok, &error);
    checks.check(ok && !reconnectedSet,
                 QStringLiteral("reconnected writer SetTopology still rejected: %1").arg(error));
    checks.check(viewsAre(call("Snapshot"), twoIds),
                 QStringLiteral("views stayed unchanged after writer disconnect/reconnect"));
    checks.check(call("Snapshot").value(QStringLiteral("seed")).toULongLong() == beforeSeed,
                 QStringLiteral("World seed stayed unchanged across rejected/reconnected writers"));

    writer.reset();
    intruder.reset();
    QDBusConnection::disconnectFromBus(QStringLiteral("topology-writer-a"));
    QDBusConnection::disconnectFromBus(QStringLiteral("topology-intruder"));
    return checks.failures == 0 ? 0 : 1;
}

static int runTopologyExplicit()
{
    CheckCounter checks;
    const QStringList defaultIds = {QStringLiteral("DP-1"), QStringLiteral("DP-2")};
    const QVariantMap before = call("Snapshot");
    const qulonglong beforeSeed = before.value(QStringLiteral("seed")).toULongLong();
    checks.check(before.value(QStringLiteral("topologyConfigured")).toBool(),
                 QStringLiteral("explicit-topology service reports topologyConfigured"));
    checks.check(viewsAre(before, defaultIds),
                 QStringLiteral("explicit-topology service starts with its configured views"));

    const QVariantList replacement = {makeView("OTHER", 0, 0, 640, 480)};
    bool ok = false;
    QString error;
    const bool setAccepted =
        topologyCall(QDBusConnection::sessionBus(), "SetTopology", replacement, &ok, &error);
    checks.check(ok && !setAccepted,
                 QStringLiteral("SetTopology rejected on explicit topology: %1").arg(error));
    const bool refreshed =
        topologyCall(QDBusConnection::sessionBus(), "RefreshTopology", replacement, &ok, &error);
    checks.check(ok && !refreshed,
                 QStringLiteral("RefreshTopology rejected on explicit topology: %1").arg(error));
    const QVariantMap after = call("Snapshot");
    checks.check(viewsAre(after, defaultIds),
                 QStringLiteral("explicit-topology views stayed unchanged"));
    checks.check(after.value(QStringLiteral("seed")).toULongLong() == beforeSeed,
                 QStringLiteral("explicit-topology World seed stayed unchanged"));
    return checks.failures == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    const QString mode = args.size() > 1 ? args.at(1) : QStringLiteral("read");

    if (mode == QLatin1String("read"))
        return runRead();
    if (mode == QLatin1String("stable"))
        return runStable();
    if (mode == QLatin1String("delta"))
        return runDelta();
    if (mode == QLatin1String("motion"))
        return runMotion();
    if (mode == QLatin1String("lifecycle"))
        return runLifecycle(args.mid(2));
    if (mode == QLatin1String("topology-refresh"))
        return runTopologyRefresh();
    if (mode == QLatin1String("topology-explicit"))
        return runTopologyExplicit();

    std::cerr << "unknown mode\n";
    return 2;
}
