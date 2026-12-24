#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusVariant>
#include <QSet>
#include <QString>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>
#include <cstdio>
#include <cstdlib>
#include <iostream>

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

static QVariantMap call(const char *method, QVariant arg = {})
{
    auto message = QDBusMessage::createMethodCall(
        QStringLiteral("org.nachotek.GalacticChaos.WorldService"),
        QStringLiteral("/org/nachotek/GalacticChaos/World"),
        QStringLiteral("org.nachotek.GalacticChaos.World1"), QString::fromLatin1(method));
    if (arg.isValid())
        message << arg;
    const QDBusReply<QVariantMap> reply = QDBusConnection::sessionBus().call(message);
    if (!reply.isValid()) {
        std::cerr << method << ": " << reply.error().message().toStdString() << '\n';
        std::exit(1);
    }
    return reply.value();
}

static QSet<QString> idsOf(const QVariantList &objects)
{
    QSet<QString> ids;
    for (const QVariant &entry : objects) {
        ids.insert(entry.toMap().value(QStringLiteral("id")).toString());
    }
    return ids;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString mode = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("read");

    auto snap = call("Snapshot");
    auto objects = decodeObjects(snap[QStringLiteral("objects")]);
    if (objects.isEmpty()) {
        std::cerr << "Snapshot returned no objects\n";
        return 1;
    }
    const qulonglong tick = snap[QStringLiteral("tick")].toULongLong();
    const QVariantMap first = objects.first().toMap();
    const QString firstId = first.value(QStringLiteral("id")).toString();

    if (mode == QLatin1String("read")) {
        if (tick == 0) {
            std::cerr << "tick did not advance from the epoch\n";
            return 1;
        }
        if (firstId.isEmpty() || !first.contains(QStringLiteral("x"))
            || !first.contains(QStringLiteral("y"))) {
            std::cerr << "object is missing id/x/y\n";
            return 1;
        }
        std::printf("%llu %d %s\n", static_cast<unsigned long long>(tick), int(objects.size()),
                    firstId.toLocal8Bit().constData());
        return 0;
    }

    if (mode == QLatin1String("stable")) {
        // Stable ids: a second Snapshot describes the same object set.
        auto snap2 = call("Snapshot");
        auto objects2 = decodeObjects(snap2[QStringLiteral("objects")]);
        if (idsOf(objects) != idsOf(objects2)) {
            std::cerr << "object id set changed between snapshots\n";
            return 1;
        }
        std::printf("%d stable\n", int(objects.size()));
        return 0;
    }

    if (mode == QLatin1String("delta")) {
        if (tick == 0) {
            std::cerr << "tick did not advance\n";
            return 1;
        }
        // Catch-up from the current cursor: fromTick must not exceed it and the
        // reply must reach at least the cursor tick.
        const auto d = call("QueryDelta", QVariant::fromValue(tick - 1));
        const auto from = d.value(QStringLiteral("fromTick")).toULongLong();
        const auto to = d.value(QStringLiteral("toTick")).toULongLong();
        const auto deltas = decodeObjects(d.value(QStringLiteral("deltas")));
        if (from > tick - 1 || to < tick || deltas.isEmpty()
            || deltas.first().toMap().value(QStringLiteral("tick")).toULongLong() != tick
            || deltas.last().toMap().value(QStringLiteral("tick")).toULongLong() != to) {
            std::cerr << "QueryDelta did not replay from the cursor to the advertised tick\n";
            return 1;
        }
        // A future cursor is an epoch mismatch: toTick must fall behind it so a
        // conforming client falls back to a Snapshot.
        const qulonglong future = tick + 1000000ULL;
        auto f = call("QueryDelta", QVariant::fromValue<qulonglong>(future));
        if (f[QStringLiteral("toTick")].toULongLong() >= future) {
            std::cerr << "future cursor was not signalled as a gap\n";
            return 1;
        }
        std::printf("delta from=%llu to=%llu covered=1 fallback=1\n",
                    static_cast<unsigned long long>(from), static_cast<unsigned long long>(to));
        return 0;
    }

    if (mode == QLatin1String("motion")) {
        QThread::msleep(350);
        auto snap2 = call("Snapshot");
        auto objects2 = decodeObjects(snap2[QStringLiteral("objects")]);
        const qulonglong tick2 = snap2[QStringLiteral("tick")].toULongLong();
        if (tick2 <= tick) {
            std::cerr << "tick did not advance during the observation window\n";
            return 1;
        }
        if (idsOf(objects) != idsOf(objects2)) {
            std::cerr << "object id set changed while stepping\n";
            return 1;
        }
        QVariantMap byId;
        for (const QVariant &entry : objects) {
            const QVariantMap m = entry.toMap();
            byId.insert(m.value(QStringLiteral("id")).toString(), m);
        }
        int moved = 0;
        for (const QVariant &entry : objects2) {
            const QVariantMap m = entry.toMap();
            const QVariantMap before = byId.value(m.value(QStringLiteral("id")).toString()).toMap();
            if (before.value(QStringLiteral("x")).toDouble() != m.value(QStringLiteral("x")).toDouble()
                || before.value(QStringLiteral("y")).toDouble() != m.value(QStringLiteral("y")).toDouble()) {
                ++moved;
            }
        }
        if (moved == 0) {
            std::cerr << "no object moved while the simulation stepped\n";
            return 1;
        }
        std::printf("motion tick %llu -> %llu moved=%d objects=%d\n",
                    static_cast<unsigned long long>(tick), static_cast<unsigned long long>(tick2),
                    moved, int(objects2.size()));
        return 0;
    }

    std::cerr << "unknown mode\n";
    return 2;
}
