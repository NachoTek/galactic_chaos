#include "worldserviceclient.h"
#include "dbusdecode.h"
#include "render/framepublication.h"
#include "render/starpoints.h"
#include "topology.h"

#include <QDataStream>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDBusVariant>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaObject>

#include <algorithm>
#include <utility>

namespace {
constexpr auto kService = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";

bool readPackedObjects(const QByteArray &bytes, QVariantList &objects)
{
    QDataStream stream(bytes);
    stream.setVersion(QDataStream::Qt_6_0);
    stream >> objects;
    return stream.status() == QDataStream::Ok && stream.atEnd();
}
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
    m_renderTimer.setSingleShot(true);
    m_renderTimer.setInterval(0);
    m_renderTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_renderTimer, &QTimer::timeout, this, &WorldServiceClient::flushRenderFrame);
}

WorldServiceClient::~WorldServiceClient() = default;

QString WorldServiceClient::serviceName() const
{
    return QString::fromLatin1(kService);
}

QVariantMap WorldServiceClient::objectById(const QString &id) const
{
    const auto index = m_objectIndices.constFind(id);
    return index == m_objectIndices.cend() ? QVariantMap{} : m_objects.at(*index).toMap();
}

QVariant WorldServiceClient::frame() const
{
    return m_frame.isEmpty() ? QVariant::fromValue(nullptr) : QVariant(m_frame);
}

void WorldServiceClient::setStatus(Status status)
{
    if (m_status == status) {
        return;
    }
    if (status != Ready) {
        m_renderTimer.stop();
        m_pendingRenderFrame = {};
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
    if (m_frame.isEmpty()) {
        return;
    }
    const bool hadObjects = !m_objects.isEmpty() || m_nativeStars;
    m_objects.clear();
    m_objectIndices.clear();
    m_nativeStars = false;
    updateRenderFrame();
    m_frame.clear();
    Q_EMIT frameChanged();
    if (hadObjects)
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
    if (m_renderOnly) {
        bus.connect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                    QString::fromLatin1(kInterface), QStringLiteral("RenderFrame"), this,
                    SLOT(onRenderFrame(qulonglong, qulonglong, QByteArray, QVariantList)));
        bus.connect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                    QString::fromLatin1(kInterface), QStringLiteral("RenderFrameFd"), this,
                    SLOT(onRenderFrameFd(qulonglong, qulonglong, QDBusUnixFileDescriptor, QByteArray)));
    } else {
        bus.connect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                    QString::fromLatin1(kInterface), QStringLiteral("DenseFrame"), this,
                    SLOT(onDenseFrame(qulonglong, qulonglong, QByteArray)));
    }

    m_watcher->addWatchedService(QString::fromLatin1(kService));
    // Subscribe to the authoritative in-process screen list (or the bound
    // source) before the first epoch publishes topology, so a screen change
    // arriving just after startup still refreshes the service.
    attachTopologySource();

    // Begin the epoch immediately. When no owner exists yet, the first method
    // call to the well-known name is what makes the bus activate the service
    // (whatever the host has installed under that name), and for a client with
    // a topology that call is SetTopology, so a normally activated service (no
    // argv/env) receives the real topology as its very first input. A client
    // with no topology never sends SetTopology: its speed and Snapshot calls
    // activate the service all the same, and the service then waits for a
    // topology this client can never send.
    beginEpoch();
}

void WorldServiceClient::stop()
{
    if (!m_started) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        setDeltaSubscription(false);
        bus.disconnect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QStringLiteral("DenseFrame"), this,
                       SLOT(onDenseFrame(qulonglong, qulonglong, QByteArray)));
        bus.disconnect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QStringLiteral("RenderFrame"), this,
                       SLOT(onRenderFrame(qulonglong, qulonglong, QByteArray, QVariantList)));
        bus.disconnect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QStringLiteral("RenderFrameFd"), this,
                       SLOT(onRenderFrameFd(qulonglong, qulonglong, QDBusUnixFileDescriptor, QByteArray)));
    }
    m_watcher->removeWatchedService(QString::fromLatin1(kService));
    detachTopologySource();
    m_started = false;
    ++m_epoch;
    m_topologyDirty = false;
    m_refreshUnsupported = false;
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

void WorldServiceClient::setDeltaSubscription(bool subscribe)
{
    auto bus = QDBusConnection::sessionBus();
    const auto service = QString::fromLatin1(kService);
    const auto path = QString::fromLatin1(kPath);
    const auto interface = QString::fromLatin1(kInterface);
    const auto signal = QStringLiteral("Delta");
    const auto slot = SLOT(onDelta(qulonglong, qulonglong, QVariantList));
    if (subscribe == m_deltaSubscribed)
        return;
    if (subscribe)
        m_deltaSubscribed = bus.connect(service, path, interface, signal, this, slot);
    else {
        bus.disconnect(service, path, interface, signal, this, slot);
        m_deltaSubscribed = false;
    }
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

    requestSnapshot(m_renderOnly ? QStringLiteral("SnapshotRender") : QStringLiteral("SnapshotPacked"));
}

void WorldServiceClient::requestSnapshot(const QString &method)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), method);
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
    if (m_renderOnly && m_nativeStars) {
        refresh();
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
    m_desiredSpeed = speed;
    m_speedExplicit = true;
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
        // be applied to a restarted service epoch. Invalidate any in-flight
        // topology refresh reply from the old epoch as well.
        ++m_epoch;
        m_topologyDirty = false;
        m_refreshUnsupported = false;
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

    // New authority epoch (first start or restart): reset the cursor, publish
    // the authoritative topology again (a restarted service has no World until
    // a client supplies one), restore the pace this client last set, then
    // refetch a full Snapshot as required by the protocol.
    beginEpoch();
}

void WorldServiceClient::beginEpoch()
{
    ++m_epoch;
    // Preserve m_topologyDirty across owner acquisition: a source change after
    // start()'s SetTopology(A) was sent but before the new owner arrives must
    // still refresh to B once the epoch becomes Ready.
    m_refreshUnsupported = false;
    if (!m_topologyConnection)
        attachTopologySource();
    setDeltaSubscription(!m_renderOnly);
    setCursor(0);
    setStatus(Connecting);
    setTopologyPublished(false);

    const QVariantList views = gatherTopology();
    if (views.isEmpty()) {
        // No topology is available in this process (e.g. a QCoreApplication
        // test client). The service may already have an explicit topology;
        // do not block the snapshot on a topology we cannot supply.
        restoreSpeedThenRefresh();
        return;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), QStringLiteral("SetTopology"));
    message << QVariant::fromValue(views);
    if (!QDBusConnection::sessionBus().callWithCallback(
            message, this, SLOT(onTopologyReply(QDBusMessage)),
            SLOT(onTopologyError(QDBusError,QDBusMessage)))) {
        setError(QStringLiteral("SetTopology call could not be dispatched"));
        restoreSpeedThenRefresh();
    }
}

void WorldServiceClient::setTopologyPublished(bool published)
{
    if (m_topologyPublished == published) {
        return;
    }
    m_topologyPublished = published;
    Q_EMIT topologyPublishedChanged();
}

void WorldServiceClient::setTopologySource(QObject *source)
{
    if (m_topologySource.data() == source) {
        return;
    }
    m_topologySource = source;
    attachTopologySource();
    Q_EMIT topologySourceChanged();
    if (m_started)
        onTopologyOutputsChanged();
}

void WorldServiceClient::ensureInternalTopology()
{
    if (m_internalTopology || m_topologySource) {
        return;
    }
    // Only meaningful in a GUI process (plasmashell). A QCoreApplication test
    // client has no screens and must not fabricate a topology.
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        m_internalTopology = new ScreenTopologySource(this);
    }
}

void WorldServiceClient::attachTopologySource()
{
    detachTopologySource();
    ensureInternalTopology();
    QObject *source = m_topologySource ? m_topologySource.data() : m_internalTopology;
    auto *topology = dynamic_cast<TopologySource *>(source);
    if (!topology)
        return;
    // Every containment has its own client and provider in the same shell
    // process, all reading the same QGuiApplication screen list. Destroying or
    // stopping the containment that performed the first SetTopology does not
    // stop the survivors: they share the process's D-Bus unique sender.
    m_topologyConnection = connect(topology, &TopologySource::outputsChanged, this,
                                   &WorldServiceClient::onTopologyOutputsChanged);
}

void WorldServiceClient::detachTopologySource()
{
    if (m_topologyConnection) {
        disconnect(m_topologyConnection);
        m_topologyConnection = {};
    }
}

void WorldServiceClient::onTopologyOutputsChanged()
{
    if (!m_started) {
        return;
    }
    if (status() == Connecting) {
        // The epoch's SetTopology/Snapshot is in flight; apply the newest
        // topology once the Snapshot proves the owner is live.
        m_topologyDirty = true;
        return;
    }
    if (status() != Ready || m_refreshUnsupported) {
        return;
    }
    sendRefreshTopology();
}

void WorldServiceClient::flushPendingTopologyRefresh()
{
    if (m_topologyDirty && m_started && status() == Ready) {
        m_topologyDirty = false;
        sendRefreshTopology();
    }
}

void WorldServiceClient::sendRefreshTopology()
{
    if (!m_started || status() != Ready || m_refreshUnsupported) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }
    const QVariantList views = gatherTopology();
    if (views.isEmpty()) {
        // A refresh is a complete replacement; never push an empty topology.
        return;
    }
    m_topologyDirty = false;
    const quint64 epoch = m_epoch;
    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), QStringLiteral("RefreshTopology"));
    // Never let a topology refresh bus-activate a stopped service. A stale
    // call racing an owner change is harmless: any new/deferred owner rejects
    // RefreshTopology until it has its own first writer.
    message.setAutoStartService(false);
    message << QVariant::fromValue(views);
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher, epoch]() {
        watcher->deleteLater();
        if (!m_started || epoch != m_epoch) {
            return;
        }
        const QDBusMessage reply = watcher->reply();
        if (reply.type() == QDBusMessage::ErrorMessage) {
            if (reply.errorName()
                == QLatin1String("org.freedesktop.DBus.Error.UnknownMethod")) {
                // Older services have no RefreshTopology: stay compatible and
                // stop retrying for the rest of this service epoch.
                m_refreshUnsupported = true;
            }
            return;
        }
        // A false reply is expected for an explicit-topology service or a
        // separate-process writer; it is non-fatal and leaves the World intact.
        if (m_topologyDirty) {
            flushPendingTopologyRefresh();
        }
    });
}

QVariantList WorldServiceClient::gatherTopology()
{
    ensureInternalTopology();
    QObject *source = m_topologySource ? m_topologySource.data() : m_internalTopology;
    auto *topology = dynamic_cast<TopologySource *>(source);
    if (!topology) {
        return {};
    }
    QVariantList views;
    const QList<OutputSnapshot> outputs = topology->outputs();
    views.reserve(outputs.size());
    for (const OutputSnapshot &output : outputs) {
        QVariantMap view;
        view.insert(QStringLiteral("id"), output.id);
        view.insert(QStringLiteral("x"), output.rect.x());
        view.insert(QStringLiteral("y"), output.rect.y());
        view.insert(QStringLiteral("w"), output.rect.width());
        view.insert(QStringLiteral("h"), output.rect.height());
        view.insert(QStringLiteral("dpr"), output.dpr);
        views.append(view);
    }
    return views;
}

void WorldServiceClient::onTopologyReply(const QDBusMessage &message)
{
    // A false reply means the service already has a topology (explicit CLI or
    // an earlier client): harmless, continue with the epoch.
    const bool accepted = message.type() == QDBusMessage::ReplyMessage
        && !message.arguments().isEmpty() && message.arguments().first().toBool();
    afterTopology(accepted);
}

void WorldServiceClient::onTopologyError(const QDBusError &error, const QDBusMessage &message)
{
    Q_UNUSED(message)
    // An older service without SetTopology must still work: fall back to the
    // snapshot path rather than failing the epoch.
    setError(error.message().isEmpty() ? QStringLiteral("SetTopology failed") : error.message());
    afterTopology(false);
}

void WorldServiceClient::afterTopology(bool accepted)
{
    Q_UNUSED(accepted)
    setTopologyPublished(true);
    restoreSpeedThenRefresh();
}

void WorldServiceClient::restoreSpeedThenRefresh()
{
    if (!m_speedExplicit) {
        // Learn the new owner's pace (e.g. explicit --speed) but never
        // overwrite a pace this client set.
        refreshSpeed();
        refresh();
        return;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kInterface), QStringLiteral("SetSpeed"));
    message << m_desiredSpeed;
    if (!QDBusConnection::sessionBus().callWithCallback(
            message, this, SLOT(onRestoreSpeedReply(QDBusMessage)),
            SLOT(onRestoreSpeedError(QDBusError,QDBusMessage)))) {
        setError(QStringLiteral("SetSpeed restore could not be dispatched"));
        refresh();
    }
}

void WorldServiceClient::onRestoreSpeedReply(const QDBusMessage &message)
{
    if (message.type() == QDBusMessage::ReplyMessage && !message.arguments().isEmpty()
        && message.arguments().first().toBool()) {
        setSpeedValue(m_desiredSpeed);
        setError(QString());
    } else {
        setError(QStringLiteral("SetSpeed restore was rejected by the service"));
    }
    refresh();
}

void WorldServiceClient::onRestoreSpeedError(const QDBusError &error, const QDBusMessage &message)
{
    Q_UNUSED(message)
    setError(error.message().isEmpty() ? QStringLiteral("SetSpeed restore failed") : error.message());
    refresh();
}

void WorldServiceClient::applySnapshot(const QVariantMap &snapshot)
{
    QVariantList objects;
    if (snapshot.contains(QStringLiteral("packedObjects"))) {
        if (!readPackedObjects(snapshot.value(QStringLiteral("packedObjects")).toByteArray(), objects)) {
            requestSnapshot(QStringLiteral("Snapshot"));
            return;
        }
    } else {
        objects = gc::decodeObjectArray(snapshot.value(QStringLiteral("objects")));
    }
    m_tick = snapshot.value(QStringLiteral("tick")).toULongLong();
    m_elapsedUsec = snapshot.value(QStringLiteral("elapsedUsec")).toULongLong();
    m_revision = snapshot.value(QStringLiteral("revision")).toUInt();
    m_objects = std::move(objects);
    indexObjects();
    m_nativeStars = snapshot.value(QStringLiteral("nativeStars")).toBool();
    // Avoid receiving the full legacy payload on the dense frame path.
    if (m_nativeStars || m_renderOnly)
        setDeltaSubscription(!m_nativeStars);
    if (snapshot.contains(QStringLiteral("starPoints"))) {
        m_starPoints = snapshot.value(QStringLiteral("starPoints")).toByteArray();
        m_sceneObjects = m_objects;
    } else {
        updateRenderFrame();
    }

    setCursor(m_tick);
    setError(QString());
    publishFrame();
    setStatus(Ready);
    Q_EMIT tickChanged();
    Q_EMIT elapsedUsecChanged();
    Q_EMIT revisionChanged();
    Q_EMIT objectsChanged();
    flushPendingTopologyRefresh();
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
    bool removed = false;
    for (const QVariant &entry : changes) {
        const QVariantMap change = entry.toMap();
        const QString id = change.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;
        const auto index = m_objectIndices.constFind(id);
        if (change.value(QStringLiteral("removed")).toBool()) {
            if (index != m_objectIndices.cend()) {
                m_objects[*index] = QVariant();
                m_objectIndices.remove(id);
                removed = modified = true;
            }
        } else if (index == m_objectIndices.cend()) {
            m_objectIndices.insert(id, m_objects.size());
            m_objects.append(change);
            modified = true;
        } else {
            // Merge so a delta may carry a partial object update.
            QVariantMap existing = m_objects.at(*index).toMap();
            for (auto it = change.cbegin(); it != change.cend(); ++it)
                existing.insert(it.key(), it.value());
            m_objects[*index] = existing;
            modified = true;
        }
    }
    if (removed) {
        m_objects.erase(std::remove_if(m_objects.begin(), m_objects.end(),
            [](const QVariant &object) { return !object.isValid(); }), m_objects.end());
        indexObjects();
    }
    if (modified) {
        updateRenderFrame();
        publishFrame();
        Q_EMIT objectsChanged();
    }
}

void WorldServiceClient::indexObjects()
{
    m_objectIndices.clear();
    m_objectIndices.reserve(m_objects.size());
    for (qsizetype i = 0; i < m_objects.size(); ++i)
        m_objectIndices.insert(m_objects.at(i).toMap().value(QStringLiteral("id")).toString(), i);
}

void WorldServiceClient::updateRenderFrame()
{
    m_starPoints.clear();
    m_sceneObjects.clear();
    if (!m_nativeStars)
        return;

    gc::splitStarFrame(m_objects, m_starPoints, m_sceneObjects);
}

void WorldServiceClient::publishFrame(const QVariant &canvas)
{
    const auto canvasObjects = sceneObjects();
    const auto points = m_nativeStars ? QVariant(m_starPoints) : QVariant();
    if (m_status == Ready && gc::sameFrameContents(m_frame, canvasObjects, points))
        return;

    m_frame = gc::makeFramePublication(m_tick, canvas.isValid() ? canvas : QVariant(canvasObjects),
                                       points);
    Q_EMIT frameChanged();
}

void WorldServiceClient::onSnapshotReply(const QDBusMessage &message)
{
    if (message.type() != QDBusMessage::ReplyMessage || message.arguments().isEmpty()) {
        setError(QStringLiteral("malformed Snapshot reply"));
        setStatus(Disconnected);
        return;
    }
    const auto snapshot = gc::decodeObjectMap(message.arguments().first());
    if (m_renderOnly && !m_deltaSubscribed
        && !snapshot.value(QStringLiteral("nativeStars")).toBool()) {
        // Probe without subscribing dense Views to the large legacy Delta.
        // For a non-dense authority install the match before asking for the
        // baseline so every subsequent Delta arrives in sender order.
        setDeltaSubscription(true);
        if (m_deltaSubscribed) {
            requestSnapshot(QStringLiteral("Snapshot"));
        } else {
            setError(QStringLiteral("Delta subscription failed"));
            setStatus(Disconnected);
        }
        return;
    }
    applySnapshot(snapshot);
}

void WorldServiceClient::onSnapshotError(const QDBusError &error, const QDBusMessage &message)
{
    if (error.type() == QDBusError::UnknownMethod && message.member() != QStringLiteral("Snapshot")) {
        if (m_renderOnly)
            setDeltaSubscription(true);
        requestSnapshot(QStringLiteral("Snapshot"));
        return;
    }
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
        const qulonglong tick = delta.value(QStringLiteral("tick")).toULongLong();
        if (tick <= m_tick)
            continue;
        applyDelta(tick,
                   delta.value(QStringLiteral("elapsedUsec")).toULongLong(),
                   gc::decodeObjectArray(delta.value(QStringLiteral("objects"))));
    }
    if (deltas.isEmpty() && toTick > m_cursor) {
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
    if (m_status != Ready || m_nativeStars) {
        // A Snapshot is in flight; its full state supersedes this delta.
        // Dense clients use the complete RenderFrame or DenseFrame instead.
        return;
    }
    if (tick <= m_tick) {
        return;
    }
    applyDelta(tick, elapsedUsec, gc::decodeObjectArray(QVariant::fromValue(changes)));
}

void WorldServiceClient::onDenseFrame(qulonglong tick, qulonglong elapsedUsec,
                                     const QByteArray &encodedObjects)
{
    if (m_status != Ready || !m_nativeStars || tick <= m_tick)
        return;

    QVariantList objects;
    if (!readPackedObjects(encodedObjects, objects)) {
        refresh();
        return;
    }
    m_objects = std::move(objects);
    indexObjects();
    updateRenderFrame();
    finishLiveFrame(tick, elapsedUsec);
}

void WorldServiceClient::onRenderFrame(qulonglong tick, qulonglong elapsedUsec,
                                       const QByteArray &points, QVariantList scene)
{
    if (m_status != Ready || !m_nativeStars || tick <= m_tick || tick <= m_pendingRenderFrame.tick)
        return;
    m_pendingRenderFrame = {tick, elapsedUsec, points, {}, std::move(scene), {}};
    if (!m_renderTimer.isActive())
        m_renderTimer.start();
}

void WorldServiceClient::onRenderFrameFd(qulonglong tick, qulonglong elapsedUsec,
                                        const QDBusUnixFileDescriptor &points, const QByteArray &sceneJson)
{
    if (m_status != Ready || !m_nativeStars || tick <= m_tick || tick <= m_pendingRenderFrame.tick
        || !points.isValid())
        return;
    m_pendingRenderFrame = {tick, elapsedUsec, {}, points, {}, sceneJson};
    if (!m_renderTimer.isActive())
        m_renderTimer.start();
}

void WorldServiceClient::flushRenderFrame()
{
    // Each RenderFrame is complete. When the GUI wakes to several queued
    // signals, only the newest still has a chance to be painted.
    auto frame = std::exchange(m_pendingRenderFrame, {});
    if (frame.tick <= m_tick)
        return;
    if (frame.file.isValid()) {
        QFile file;
        if (!file.open(frame.file.fileDescriptor(), QIODevice::ReadOnly))
            return;
        const qint64 size = file.size();
        if (size < 0 || size % sizeof(gc::StarPoint) != 0 || size > 64 * 1024 * 1024)
            return;
        if (size > 0) {
            // Recipients share the file offset. Mapping makes reads independent.
            auto *data = file.map(0, size);
            if (!data)
                return;
            frame.points = QByteArray(reinterpret_cast<const char *>(data), size);
            file.unmap(data);
        }
    }
    QVariant canvas;
    if (frame.file.isValid()) {
        const auto document = QJsonDocument::fromJson(frame.sceneJson);
        if (!document.isArray())
            return;
        // Qt Quick materializes a QJsonArray as a JavaScript array. The
        // paint layers traverse it repeatedly, so avoid converting each
        // object's properties at every access through a QVariantList.
        const auto objects = document.array();
        canvas = objects;
        m_sceneObjects = objects.toVariantList();
    } else {
        m_sceneObjects = gc::decodeObjectArray(QVariant::fromValue(frame.scene));
    }
    m_starPoints = std::move(frame.points);
    m_objects = m_sceneObjects;
    indexObjects();
    finishLiveFrame(frame.tick, frame.elapsedUsec, canvas);
}

void WorldServiceClient::finishLiveFrame(qulonglong tick, qulonglong elapsedUsec,
                                         const QVariant &canvas)
{
    m_tick = tick;
    m_elapsedUsec = elapsedUsec;
    setCursor(tick);
    Q_EMIT tickChanged();
    Q_EMIT elapsedUsecChanged();
    publishFrame(canvas);
    Q_EMIT objectsChanged();
}
