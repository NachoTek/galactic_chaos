#include "topology.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMetaObject>
#include <QSet>
#include <QGuiApplication>
#include <QScreen>

#include <algorithm>
#include <atomic>

namespace {

// Reads a JSON-ish variant map entry: accepts numbers and numeric strings.
qreal realValue(const QVariantMap &map, const QStringList &keys, qreal fallback,
                bool *ok = nullptr)
{
    for (const QString &key : keys) {
        if (!map.contains(key)) {
            continue;
        }
        const QVariant value = map.value(key);
        if (value.canConvert<double>()) {
            bool converted = false;
            const double d = value.toDouble(&converted);
            if (converted) {
                if (ok) {
                    *ok = true;
                }
                return d;
            }
        }
    }
    if (ok) {
        *ok = false;
    }
    return fallback;
}

// Parses one raw entry into a validated OutputSnapshot. Entries are rejected
// rather than clamped: an invalid provider value must not silently deform the
// World.
bool parseOutput(const QVariantMap &map, OutputSnapshot *out)
{
    const QString id = map.value(QStringLiteral("id")).toString();
    if (id.isEmpty()) {
        return false;
    }

    bool haveX = false;
    bool haveY = false;
    bool haveW = false;
    bool haveH = false;
    const qreal x = realValue(map, {QStringLiteral("x")}, 0.0, &haveX);
    const qreal y = realValue(map, {QStringLiteral("y")}, 0.0, &haveY);
    const qreal w = realValue(map, {QStringLiteral("width"), QStringLiteral("w")}, 0.0, &haveW);
    const qreal h = realValue(map, {QStringLiteral("height"), QStringLiteral("h")}, 0.0, &haveH);
    const qreal dpr = realValue(map, {QStringLiteral("dpr")}, 1.0);

    if (!haveX || !haveY || !haveW || !haveH) {
        return false;
    }
    if (w <= 0.0 || h <= 0.0 || dpr <= 0.0) {
        return false;
    }

    bool enabled = true;
    if (map.contains(QStringLiteral("enabled"))) {
        enabled = map.value(QStringLiteral("enabled")).toBool();
    }
    if (!enabled) {
        return false;
    }

    OutputSnapshot snapshot;
    snapshot.id = id;
    snapshot.rect = QRectF(x, y, w, h);
    snapshot.dpr = dpr;
    snapshot.enabled = true;
    *out = snapshot;
    return true;
}

QVector<OutputSnapshot> parseOutputs(const QVariantList &list)
{
    QVector<OutputSnapshot> parsed;
    parsed.reserve(list.size());
    QSet<QString> seen;
    for (const QVariant &entry : list) {
        OutputSnapshot snapshot;
        if (!parseOutput(entry.toMap(), &snapshot)) {
            continue;
        }
        if (seen.contains(snapshot.id)) {
            continue; // Stable ids are unique; drop duplicates deterministically.
        }
        seen.insert(snapshot.id);
        parsed.append(snapshot);
    }
    return parsed;
}

} // namespace

JsonTopologySource::JsonTopologySource(QObject *parent)
    : TopologySource(parent)
{
}

void JsonTopologySource::setJson(const QString &json)
{
    if (m_json == json) {
        return;
    }
    m_json = json;

    QVector<OutputSnapshot> parsed;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error == QJsonParseError::NoError && document.isArray()) {
        QVariantList list;
        const QJsonArray array = document.array();
        list.reserve(array.size());
        for (const QJsonValue &value : array) {
            if (value.isObject()) {
                list.append(value.toObject().toVariantMap());
            }
        }
        parsed = parseOutputs(list);
    }
    m_outputs = parsed;
    Q_EMIT jsonChanged();
    Q_EMIT outputsChanged();
}

void JsonTopologySource::setOutputs(const QVariantList &outputs)
{
    m_outputs = parseOutputs(outputs);
    Q_EMIT outputsChanged();
}

ScreenTopologySource::ScreenTopologySource(QObject *parent)
    : TopologySource(parent)
{
    // Process-wide screen lifecycle. Every provider instance in this process
    // (one per wallpaper root) learns about the same changes; each refreshes
    // its own snapshot, but the computed view set is identical.
    if (QGuiApplication *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::screenAdded, this,
                [this](QScreen *screen) { connectScreen(screen); refresh(); });
        connect(app, &QGuiApplication::screenRemoved, this,
                [this](QScreen *screen) {
                    for (int i = m_screens.size() - 1; i >= 0; --i) {
                        if (m_screens.at(i).data() == screen || m_screens.at(i).isNull()) {
                            m_screens.removeAt(i);
                        }
                    }
                    if (screen) {
                        disconnect(screen, nullptr, this, nullptr);
                    }
                    refresh();
                });
        connect(app, &QGuiApplication::primaryScreenChanged, this, &ScreenTopologySource::refresh);
    }
    for (QScreen *screen : QGuiApplication::screens()) {
        connectScreen(screen);
    }
    refresh();
}

ScreenTopologySource::~ScreenTopologySource()
{
    disconnectScreens();
}

void ScreenTopologySource::connectScreen(QScreen *screen)
{
    if (!screen) {
        return;
    }
    for (const QPointer<QScreen> &known : m_screens) {
        if (known.data() == screen) {
            return;
        }
    }
    m_screens.append(QPointer<QScreen>(screen));
    // Geometry/DPR changes are the authoritative hotplug/rearrangement signal.
    // Qt 6 has no QScreen::devicePixelRatioChanged; a scale change is reported
    // through geometryChanged and the DPI/size notifications, so listen to
    // those and re-read devicePixelRatio() on every refresh.
    connect(screen, &QScreen::geometryChanged, this, &ScreenTopologySource::refresh);
    connect(screen, &QScreen::logicalDotsPerInchChanged, this, &ScreenTopologySource::refresh);
    connect(screen, &QScreen::physicalDotsPerInchChanged, this, &ScreenTopologySource::refresh);
    connect(screen, &QScreen::physicalSizeChanged, this, &ScreenTopologySource::refresh);
    connect(screen, &QScreen::orientationChanged, this, &ScreenTopologySource::refresh);
}

void ScreenTopologySource::disconnectScreens()
{
    for (const QPointer<QScreen> &screen : m_screens) {
        if (screen) {
            disconnect(screen.data(), nullptr, this, nullptr);
        }
    }
    m_screens.clear();
}

void ScreenTopologySource::refresh()
{
    QList<OutputSnapshot> next;
    const QList<QScreen *> screens = QGuiApplication::screens();
    next.reserve(screens.size());
    for (int index = 0; index < screens.size(); ++index) {
        QScreen *screen = screens.at(index);
        if (!screen) {
            continue;
        }
        const QRect geometry = screen->geometry();
        if (geometry.width() <= 0 || geometry.height() <= 0) {
            continue;
        }
        QString id = screen->name();
        if (id.isEmpty()) {
            // An unnamed output (e.g. Qt's offscreen platform) still exists as
            // a real rect. Give it a deterministic id so the view set stays
            // complete; a wallpaper root whose own Screen.name is empty cannot
            // match it and will log a missing view rather than draw the World
            // origin.
            id = QStringLiteral("screen-%1").arg(index);
        }
        OutputSnapshot snapshot;
        snapshot.id = id;
        snapshot.rect = QRectF(geometry);
        snapshot.dpr = screen->devicePixelRatio() > 0.0 ? screen->devicePixelRatio() : 1.0;
        snapshot.enabled = true;
        next.append(snapshot);
    }

    std::sort(next.begin(), next.end(), [](const OutputSnapshot &a, const OutputSnapshot &b) {
        return a.id < b.id;
    });

    bool same = next.size() == m_outputs.size();
    if (same) {
        for (int i = 0; i < next.size(); ++i) {
            const OutputSnapshot &a = next.at(i);
            const OutputSnapshot &b = m_outputs.at(i);
            if (a.id != b.id || a.rect != b.rect || !qFuzzyCompare(a.dpr, b.dpr)
                || a.enabled != b.enabled) {
                same = false;
                break;
            }
        }
    }
    if (same) {
        return;
    }
    m_outputs = next;
    Q_EMIT outputsChanged();
}

QList<OutputSnapshot> ScreenTopologySource::outputs() const
{
    return m_outputs;
}

QStringList ScreenTopologySource::screenNames() const
{
    QStringList names;
    names.reserve(m_outputs.size());
    for (const OutputSnapshot &output : m_outputs) {
        names.append(output.id);
    }
    return names;
}

bool ScreenTopologySource::claimStartupSpeedWriter()
{
    // One election per process, regardless of how many containments load.
    static std::atomic_bool claimed{false};
    return !claimed.exchange(true);
}

QString ScreenTopologySource::describe() const
{
    QStringList parts;
    for (const OutputSnapshot &output : m_outputs) {
        parts << QStringLiteral("%1@%2,%3 %4x%5 dpr %6")
                     .arg(output.id)
                     .arg(output.rect.x())
                     .arg(output.rect.y())
                     .arg(output.rect.width())
                     .arg(output.rect.height())
                     .arg(output.dpr);
    }
    return parts.join(QStringLiteral("; "));
}

TopologyModel::TopologyModel(QObject *parent)
    : QObject(parent)
{
}

QObject *TopologyModel::source() const
{
    return m_sourceObject.data();
}

void TopologyModel::setSource(QObject *source)
{
    if (m_sourceObject.data() == source) {
        return;
    }

    if (m_source) {
        disconnect(m_source, nullptr, this, nullptr);
    }

    m_sourceObject = source;
    m_source = qobject_cast<TopologySource *>(source);

    if (m_source) {
        connect(m_source, &TopologySource::outputsChanged, this, &TopologyModel::reload);
        reload();
    } else {
        // An unusable source yields an empty view set, never stale geometry.
        applyOutputs({});
    }
    Q_EMIT sourceChanged();
}

void TopologyModel::reload()
{
    if (!m_source) {
        return;
    }
    // Read the provider once and apply the whole set in one step; a provider
    // must not expose a partially updated topology to consumers.
    const QList<OutputSnapshot> outputs = m_source->outputs();
    QVector<OutputSnapshot> copy;
    copy.reserve(outputs.size());
    for (const OutputSnapshot &output : outputs) {
        copy.append(output);
    }
    applyOutputs(copy);
}

void TopologyModel::setOutputs(const QVariantList &outputs)
{
    applyOutputs(parseOutputs(outputs));
}

void TopologyModel::applyOutputs(const QVector<OutputSnapshot> &outputs)
{
    m_outputs = outputs;

    QRectF bounds;
    bool first = true;
    for (const OutputSnapshot &output : m_outputs) {
        if (!output.enabled) {
            continue;
        }
        bounds = first ? output.rect : bounds.united(output.rect);
        first = false;
    }
    m_bounds = first ? QRectF() : bounds;

    // One atomic notification per topology change. Consumers must treat this
    // as "the whole view set changed", not an incremental add/remove.
    Q_EMIT viewsChanged();
    Q_EMIT boundsChanged();
}

const OutputSnapshot *TopologyModel::find(const QString &viewId) const
{
    for (const OutputSnapshot &output : m_outputs) {
        if (output.id == viewId) {
            return &output;
        }
    }
    return nullptr;
}

QRectF TopologyModel::worldBounds() const
{
    return m_bounds;
}

QVariantList TopologyModel::views() const
{
    QVariantList list;
    list.reserve(m_outputs.size());
    for (const OutputSnapshot &output : m_outputs) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), output.id);
        map.insert(QStringLiteral("x"), output.rect.x());
        map.insert(QStringLiteral("y"), output.rect.y());
        map.insert(QStringLiteral("w"), output.rect.width());
        map.insert(QStringLiteral("h"), output.rect.height());
        map.insert(QStringLiteral("dpr"), output.dpr);
        list.append(map);
    }
    return list;
}

QPointF TopologyModel::toWorld(const QString &viewId, qreal x, qreal y) const
{
    if (const OutputSnapshot *output = find(viewId)) {
        return QPointF(output->rect.x() + x, output->rect.y() + y);
    }
    return QPointF(x, y);
}

QPointF TopologyModel::toView(const QString &viewId, qreal x, qreal y) const
{
    if (const OutputSnapshot *output = find(viewId)) {
        return QPointF(x - output->rect.x(), y - output->rect.y());
    }
    return QPointF(x, y);
}

QRectF TopologyModel::clipFor(const QString &viewId) const
{
    if (const OutputSnapshot *output = find(viewId)) {
        return QRectF(0.0, 0.0, output->rect.width(), output->rect.height());
    }
    return QRectF();
}

QRectF TopologyModel::worldRectFor(const QString &viewId) const
{
    if (const OutputSnapshot *output = find(viewId)) {
        return output->rect;
    }
    return QRectF();
}

QVariantMap TopologyModel::viewAt(qreal worldX, qreal worldY) const
{
    for (const OutputSnapshot &output : m_outputs) {
        const QRectF &r = output.rect;
        // Half-open: right/bottom edges belong to the neighbouring output.
        if (worldX >= r.x() && worldX < r.x() + r.width() && worldY >= r.y()
            && worldY < r.y() + r.height()) {
            QVariantMap map;
            map.insert(QStringLiteral("id"), output.id);
            map.insert(QStringLiteral("x"), r.x());
            map.insert(QStringLiteral("y"), r.y());
            map.insert(QStringLiteral("w"), r.width());
            map.insert(QStringLiteral("h"), r.height());
            map.insert(QStringLiteral("dpr"), output.dpr);
            return map;
        }
    }
    return {};
}

QVariantMap TopologyModel::viewForScreen(const QString &screenName) const
{
    if (screenName.isEmpty()) {
        return {};
    }
    for (const OutputSnapshot &output : m_outputs) {
        if (output.id.compare(screenName, Qt::CaseInsensitive) == 0) {
            QVariantMap map;
            map.insert(QStringLiteral("id"), output.id);
            map.insert(QStringLiteral("x"), output.rect.x());
            map.insert(QStringLiteral("y"), output.rect.y());
            map.insert(QStringLiteral("w"), output.rect.width());
            map.insert(QStringLiteral("h"), output.rect.height());
            map.insert(QStringLiteral("dpr"), output.dpr);
            return map;
        }
    }
    return {};
}

QVariantList TopologyModel::localClipsFor(qreal x, qreal y, qreal w, qreal h) const
{
    QVariantList clips;
    if (w <= 0.0 || h <= 0.0) {
        return clips;
    }

    const qreal worldLeft = x;
    const qreal worldTop = y;
    const qreal worldRight = x + w;
    const qreal worldBottom = y + h;

    for (const OutputSnapshot &output : m_outputs) {
        const QRectF &r = output.rect;
        const qreal left = std::max(worldLeft, r.x());
        const qreal top = std::max(worldTop, r.y());
        const qreal right = std::min(worldRight, r.x() + r.width());
        const qreal bottom = std::min(worldBottom, r.y() + r.height());
        // Half-open: touching edges produce an empty (zero-area) clip.
        if (right <= left || bottom <= top) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("id"), output.id);
        map.insert(QStringLiteral("x"), left - r.x());
        map.insert(QStringLiteral("y"), top - r.y());
        map.insert(QStringLiteral("w"), right - left);
        map.insert(QStringLiteral("h"), bottom - top);
        map.insert(QStringLiteral("dpr"), output.dpr);
        clips.append(map);
    }
    return clips;
}
