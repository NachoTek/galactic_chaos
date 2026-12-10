#include "worldserviceclient.h"
#include "dbusdecode.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusVariant>
#include <QMetaObject>

namespace {
constexpr auto kService = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";
} // namespace

WorldServiceClient::WorldServiceClient(QObject *parent)
    : QObject(parent)
    , m_watcher(new QDBusServiceWatcher(QString::fromLatin1(kService),
                                        QDBusConnection::sessionBus(),
                                        QDBusServiceWatcher::WatchForOwnerChange,
                                        this))
{
    connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            &WorldServiceClient::onServiceOwnerChanged);
}

WorldServiceClient::~WorldServiceClient() = default;

QString WorldServiceClient::serviceName() const
{
    return QString::fromLatin1(kService);
}

QVariantMap WorldServiceClient::objectById(const QString &id) const
{
    for (const QVariant &entry : m_objects) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("id")).toString() == id) {
            return map;
        }
    }
    return {};
}

void WorldServiceClient::setStatus(Status status)
{
    if (m_status == status) {
        return;
    }
    m_status = status;
    Q_EMIT statusChanged();
}

void WorldServiceClient::setError(const QString &error)
{
    if (m_lastError == error) {
        return;
    }
    m_lastError = error;
    Q_EMIT lastErrorChanged();
}

void WorldServiceClient::setCursor(qulonglong cursor)
{
    if (m_cursor == cursor) {
        return;
    }
    m_cursor = cursor;
    Q_EMIT cursorChanged();
}

void WorldServiceClient::clearObjects()
{
    if (m_objects.isEmpty()) {
        return;
    }
    m_objects.clear();
    Q_EMIT objectsChanged();
}

void WorldServiceClient::start()
{
    if (m_started) {
        return;
    }
    m_started = true;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        setError(QStringLiteral("no session bus connection"));
        setStatus(Disconnected);
        return;
    }

    // Subscriptions are idempotent; reconnecting after an owner change uses
    // the same signal match rule, so register it once here.
    bus.connect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                QString::fromLatin1(kInterface), QStringLiteral("Delta"), this,
                SLOT(onDelta(qulonglong, qulonglong, QVariantList)));

    m_watcher->addWatchedService(QString::fromLatin1(kService));

    const bool present = bus.interface()
                             ? bus.interface()->isServiceRegistered(QString::fromLatin1(kService)).value()
                             : false;
    if (present) {
        setStatus(Connecting);
        refresh();
    } else {
        // The watcher will drive us into Connecting when the owner appears.
        clearObjects();
        setStatus(Disconnected);
    }
}

void WorldServiceClient::stop()
{
    if (!m_started) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        bus.disconnect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QStringLiteral("Delta"), this,
                       SLOT(onDelta(qulonglong, qulonglong, QVariantList)));
    }
    m_watcher->removeWatchedService(QString::fromLatin1(kService));
    m_started = false;
    m_tick = 0;
    m_elapsedUsec = 0;
    m_revision = 0;
    setCursor(0);
    clearObjects();
    setStatus(Disconnected);
    Q_EMIT tickChanged();
    Q_EMIT elapsedUsecChanged();
    Q_EMIT revisionChanged();
}

void WorldServiceClient::refresh()
{
    if (!m_started) {
        start();
        if (!m_started) {
            return;
        }
    }
    if (status() == Disconnected) {
        setStatus(Connecting);
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), QStringLiteral("Snapshot"));
    if (!QDBusConnection::sessionBus().callWithCallback(message, this,
                                                        SLOT(onSnapshotReply(QDBusMessage)),
                                                        SLOT(onSnapshotError(QDBusError,QDBusMessage)))) {
        setError(QStringLiteral("Snapshot call could not be dispatched"));
        setStatus(Disconnected);
    }
}

void WorldServiceClient::catchUp()
{
    if (!m_started) {
        return;
    }
    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), QStringLiteral("QueryDelta"));
    message << QVariant::fromValue<qulonglong>(m_cursor);
    if (!QDBusConnection::sessionBus().callWithCallback(message, this,
                                                       SLOT(onDeltaReply(QDBusMessage)),
                                                       SLOT(onDeltaError(QDBusError,QDBusMessage)))) {
        setError(QStringLiteral("QueryDelta call could not be dispatched"));
    }
}

void WorldServiceClient::setSpeedValue(double speed)
{
    if (qFuzzyCompare(m_speed, speed)) {
        return;
    }
    m_speed = speed;
    Q_EMIT speedChanged();
}

void WorldServiceClient::setSpeed(double speed)
{
    m_pendingSpeed = speed;
    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), QStringLiteral("SetSpeed"));
    message << speed;
    if (!QDBusConnection::sessionBus().callWithCallback(message, this,
                                                        SLOT(onSetSpeedReply(QDBusMessage)),
                                                        SLOT(onSetSpeedError(QDBusError,QDBusMessage)))) {
        setError(QStringLiteral("SetSpeed call could not be dispatched"));
    }
}

void WorldServiceClient::refreshSpeed()
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    message << QString::fromLatin1(kInterface) << QStringLiteral("speed");
    if (!QDBusConnection::sessionBus().callWithCallback(message, this,
                                                        SLOT(onSpeedReply(QDBusMessage)),
                                                        SLOT(onSpeedError(QDBusError,QDBusMessage)))) {
        setError(QStringLiteral("speed read could not be dispatched"));
    }
}

void WorldServiceClient::onSetSpeedReply(const QDBusMessage &message)
{
    if (message.type() != QDBusMessage::ReplyMessage || message.arguments().isEmpty()
        || !message.arguments().first().toBool()) {
        setError(QStringLiteral("SetSpeed was rejected by the service"));
        return;
    }
    setError(QString());
    setSpeedValue(m_pendingSpeed);
}

void WorldServiceClient::onSetSpeedError(const QDBusError &error, const QDBusMessage &message)
{
    Q_UNUSED(message)
    setError(error.message().isEmpty() ? QStringLiteral("SetSpeed failed") : error.message());
}

void WorldServiceClient::onSpeedReply(const QDBusMessage &message)
{
    if (message.type() != QDBusMessage::ReplyMessage || message.arguments().isEmpty()) {
        return;
    }
    // Properties.Get replies with a QDBusVariant wrapping the property value.
    QVariant value = message.arguments().first();
    if (value.canConvert<QDBusVariant>()) {
        value = value.value<QDBusVariant>().variant();
    }
    bool ok = false;
    const double speed = value.toDouble(&ok);
    if (ok) {
        setSpeedValue(speed);
    }
}

void WorldServiceClient::onSpeedError(const QDBusError &error, const QDBusMessage &message)
{
    Q_UNUSED(message)
    setError(error.message().isEmpty() ? QStringLiteral("speed read failed") : error.message());
}

void WorldServiceClient::onServiceOwnerChanged(const QString &service, const QString &oldOwner,
                                               const QString &newOwner)
{
    Q_UNUSED(service)
    Q_UNUSED(oldOwner)

    if (newOwner.isEmpty()) {
        // Authority gone: drop the cursor and state; a stale delta must never
        // be applied to a restarted service epoch.
        setCursor(0);
        m_tick = 0;
        m_elapsedUsec = 0;
        m_revision = 0;
        clearObjects();
        setStatus(Disconnected);
        Q_EMIT tickChanged();
        Q_EMIT elapsedUsecChanged();
        Q_EMIT revisionChanged();
        return;
    }

    // New authority epoch (first start or restart): reset the cursor and
    // refetch a full Snapshot as required by the protocol. The pace multiplier
    // is service state, so read the new epoch's value back too.
    setCursor(0);
    setStatus(Connecting);
    refresh();
    refreshSpeed();
}

void WorldServiceClient::applySnapshot(const QVariantMap &snapshot)
{
    m_tick = snapshot.value(QStringLiteral("tick")).toULongLong();
    m_elapsedUsec = snapshot.value(QStringLiteral("elapsedUsec")).toULongLong();
    m_revision = snapshot.value(QStringLiteral("revision")).toUInt();
    m_objects = gc::decodeObjectArray(snapshot.value(QStringLiteral("objects")));

    setCursor(m_tick);
    setError(QString());
    setStatus(Ready);
    Q_EMIT tickChanged();
    Q_EMIT elapsedUsecChanged();
    Q_EMIT revisionChanged();
    Q_EMIT objectsChanged();
}

void WorldServiceClient::applyDelta(qulonglong tick, qulonglong elapsedUsec,
                                    const QVariantList &changes)
{
    m_elapsedUsec = elapsedUsec;
    if (tick != m_tick) {
        m_tick = tick;
        Q_EMIT tickChanged();
        Q_EMIT elapsedUsecChanged();
    }

    setCursor(tick);

    if (changes.isEmpty()) {
        return;
    }

    bool modified = false;
    for (const QVariant &entry : changes) {
        const QVariantMap change = entry.toMap();
        const QString id = change.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            continue;
        }
        // Lifecycle tombstone (#24): drop the object. The v1 decoder tolerates
        // unknown keys, so a client that did not understand `removed` would
        // simply keep its stale object; we honour it.
        if (change.value(QStringLiteral("removed")).toBool()) {
            for (int i = 0; i < m_objects.size(); ++i) {
                if (m_objects.at(i).toMap().value(QStringLiteral("id")).toString() == id) {
                    m_objects.removeAt(i);
                    modified = true;
                    break;
                }
            }
            continue;
        }
        bool replaced = false;
        for (int i = 0; i < m_objects.size(); ++i) {
            QVariantMap existing = m_objects.at(i).toMap();
            if (existing.value(QStringLiteral("id")).toString() == id) {
                // Merge so a delta may carry a partial object update.
                for (auto it = change.cbegin(); it != change.cend(); ++it) {
                    existing.insert(it.key(), it.value());
                }
                m_objects[i] = existing;
                replaced = true;
                modified = true;
                break;
            }
        }
        if (!replaced) {
            m_objects.append(change);
            modified = true;
        }
    }
    if (modified) {
        Q_EMIT objectsChanged();
    }
}

void WorldServiceClient::onSnapshotReply(const QDBusMessage &message)
{
    if (message.type() != QDBusMessage::ReplyMessage || message.arguments().isEmpty()) {
        setError(QStringLiteral("malformed Snapshot reply"));
        setStatus(Disconnected);
        return;
    }
    applySnapshot(gc::decodeObjectMap(message.arguments().first()));
}

void WorldServiceClient::onSnapshotError(const QDBusError &error, const QDBusMessage &message)
{
    Q_UNUSED(message)
    setError(error.message().isEmpty() ? QStringLiteral("Snapshot failed") : error.message());
    // Keep watcher-driven recovery: a transient error does not unregister the
    // service, so try again on the next owner/refresh event.
    setStatus(Disconnected);
}

void WorldServiceClient::onDeltaReply(const QDBusMessage &message)
{
    if (message.type() != QDBusMessage::ReplyMessage || message.arguments().isEmpty()) {
        setError(QStringLiteral("malformed QueryDelta reply"));
        return;
    }
    const QVariantMap reply = gc::decodeObjectMap(message.arguments().first());
    const qulonglong fromTick = reply.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong toTick = reply.value(QStringLiteral("toTick")).toULongLong();

    // Epoch mismatch: the retained change window no longer covers the cursor
    // (or the authority restarted). A full Snapshot is the only safe answer.
    if (fromTick > m_cursor || toTick < m_cursor) {
        refresh();
        return;
    }

    const QVariantList deltas = gc::decodeObjectArray(reply.value(QStringLiteral("deltas")));
    for (const QVariant &entry : deltas) {
        const QVariantMap delta = entry.toMap();
        applyDelta(delta.value(QStringLiteral("tick")).toULongLong(),
                   delta.value(QStringLiteral("elapsedUsec")).toULongLong(),
                   gc::decodeObjectArray(delta.value(QStringLiteral("objects"))));
    }
    if (deltas.isEmpty()) {
        setCursor(toTick);
    }
}

void WorldServiceClient::onDeltaError(const QDBusError &error, const QDBusMessage &message)
{
    Q_UNUSED(message)
    setError(error.message().isEmpty() ? QStringLiteral("QueryDelta failed") : error.message());
}

void WorldServiceClient::onDelta(qulonglong tick, qulonglong elapsedUsec, QVariantList changes)
{
    if (m_status != Ready) {
        // A Snapshot is in flight; its full state supersedes this delta.
        return;
    }
    if (tick <= m_tick) {
        return;
    }
    applyDelta(tick, elapsedUsec, gc::decodeObjectArray(QVariant::fromValue(changes)));
}
