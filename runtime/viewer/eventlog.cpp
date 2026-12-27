// runtime/viewer/eventlog.cpp — Single-window per-run event file (#59).
//
// The core headers must be included before the Qt headers: Qt defines `emit`
// as an empty macro, which would break Cycle::emit().
#include "core/cycle.h"
#include "core/world.h"

#include "eventlog.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonValue>

#include <cmath>
#include <limits>

namespace {

constexpr quint64 kMaxSafeJsonInteger = (quint64{1} << 53) - 1;

QJsonValue exactInteger(quint64 value, const QString &text)
{
    if (value <= kMaxSafeJsonInteger)
        return QJsonValue(static_cast<qint64>(value));
    return QJsonValue(text);
}

bool eventHasObjectId(galactic::EventKind kind)
{
    switch (kind) {
    case galactic::EventKind::TickAdvanced:
    case galactic::EventKind::CyclePhaseChanged:
    case galactic::EventKind::DustDepleted:
    case galactic::EventKind::EndgameReached:
    case galactic::EventKind::BigBang:
        return false;
    default:
        return true;
    }
}

bool eventHasLocation(galactic::EventKind kind)
{
    switch (kind) {
    case galactic::EventKind::TickAdvanced:
    case galactic::EventKind::CyclePhaseChanged:
    case galactic::EventKind::DustDepleted:
    case galactic::EventKind::EndgameReached:
        return false;
    default:
        return true;
    }
}

QVariantMap eventDetails(const galactic::Event &event)
{
    QVariantMap details;
    details.insert(QStringLiteral("x"), event.x);
    details.insert(QStringLiteral("y"), event.y);
    details.insert(QStringLiteral("mass"), event.mass);
    details.insert(QStringLiteral("radius"), event.radius);
    switch (event.kind) {
    case galactic::EventKind::CyclePhaseChanged:
        details.insert(QStringLiteral("phase"), int(event.mass));
        details.insert(QStringLiteral("phaseName"),
                       QString::fromLatin1(galactic::cyclePhaseName(
                           static_cast<galactic::CyclePhase>(int(event.mass)))));
        details.insert(QStringLiteral("cycleElapsedSeconds"), event.radius);
        details.insert(QStringLiteral("cycleIndex"),
                       QVariant::fromValue<qulonglong>(event.objectId));
        break;
    case galactic::EventKind::DustDepleted:
        details.insert(QStringLiteral("initialDust"), event.mass);
        details.insert(QStringLiteral("cycleElapsedSeconds"), event.radius);
        details.insert(QStringLiteral("cycleIndex"),
                       QVariant::fromValue<qulonglong>(event.objectId));
        break;
    case galactic::EventKind::EndgameReached:
        details.insert(QStringLiteral("cycleElapsedSeconds"), event.mass);
        details.insert(QStringLiteral("blackHoleCount"),
                       QVariant::fromValue<qulonglong>(
                           static_cast<qulonglong>(std::llround(event.radius))));
        details.insert(QStringLiteral("cycleIndex"),
                       QVariant::fromValue<qulonglong>(event.objectId));
        break;
    case galactic::EventKind::BigBang:
        details.insert(QStringLiteral("cycleIndex"),
                       QVariant::fromValue<qulonglong>(event.objectId));
        details.insert(QStringLiteral("initialDust"), event.mass);
        break;
    default:
        break;
    }
    return details;
}

QString elapsedText(double seconds)
{
    return QString::number(seconds, 'f', 6);
}

} // namespace

void ViewerEventLog::beginRun(const QString &directory, const QJsonObject &header,
                              const QString &seedText)
{
    const QString stamp = QDateTime::currentDateTimeUtc()
        .toString(QStringLiteral("yyyyMMdd'T'HHmmsszzz'Z'"));
    beginRunAt(directory, header, seedText, stamp);
}

void ViewerEventLog::beginRunAt(const QString &directory, const QJsonObject &header,
                                const QString &seedText, const QString &timestamp)
{
    endRun();
    active_ = true;
    ++revision_;

    if (!QDir().mkpath(directory)) {
        setError(QStringLiteral("Cannot create event log directory %1").arg(directory), false);
        return;
    }

    const QString stamp = timestamp.isEmpty()
        ? QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmsszzz'Z'"))
        : timestamp;
    const QString base = QStringLiteral("run-%1-seed-%2").arg(stamp, seedText);
    QDir root(directory);
    QString path;
    for (int suffix = 1; ; ++suffix) {
        const QString candidate = suffix == 1
            ? root.filePath(base + QStringLiteral(".jsonl"))
            : root.filePath(QStringLiteral("%1-%2.jsonl").arg(base).arg(suffix));
        file_.setFileName(candidate);
        if (file_.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            path = candidate;
            break;
        }
        if (!QFileInfo::exists(candidate)) {
            setError(QStringLiteral("Cannot create event log %1: %2")
                         .arg(candidate, file_.errorString()), false);
            return;
        }
    }
    fileOpen_ = true;
    path_ = path;

    const QByteArray line = QJsonDocument(header).toJson(QJsonDocument::Compact) + '\n';
    if (file_.write(line) != line.size() || !file_.flush()) {
        const QString detail = file_.errorString();
        file_.close();
        fileOpen_ = false;
        path_.clear();
        setError(QStringLiteral("Cannot write event log header %1: %2").arg(path, detail), false);
    }
}

void ViewerEventLog::endRun()
{
    if (fileOpen_) {
        file_.flush();
        file_.close();
    }
    fileOpen_ = false;
    active_ = false;
    path_.clear();
    error_.clear();
    events_.clear();
    gaps_.clear();
    seenThrough_ = 0;
}

void ViewerEventLog::setError(const QString &error, bool bumpRevision)
{
    if (error == error_)
        return;
    error_ = error;
    if (bumpRevision)
        ++revision_;
}

void ViewerEventLog::writeLine(const QJsonObject &object)
{
    if (!fileOpen_)
        return;
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    if (file_.write(line) != line.size()) {
        const QString detail = file_.errorString();
        file_.close();
        fileOpen_ = false;
        setError(QStringLiteral("Cannot write event log %1: %2").arg(path_, detail), true);
    }
}

void ViewerEventLog::flushFile()
{
    if (!fileOpen_)
        return;
    if (!file_.flush()) {
        const QString detail = file_.errorString();
        file_.close();
        fileOpen_ = false;
        setError(QStringLiteral("Cannot flush event log %1: %2").arg(path_, detail), true);
    }
}

QVariantMap ViewerEventLog::eventMap(const Record &record) const
{
    const galactic::Event &event = record.event;
    QVariantMap map;
    map.insert(QStringLiteral("type"), QStringLiteral("event"));
    map.insert(QStringLiteral("sequence"), QVariant::fromValue<qulonglong>(record.sequence));
    map.insert(QStringLiteral("sequenceText"), QString::number(record.sequence));
    map.insert(QStringLiteral("kind"), QString::fromLatin1(galactic::eventKindName(event.kind)));
    map.insert(QStringLiteral("kindId"), int(event.kind));
    map.insert(QStringLiteral("tick"), QVariant::fromValue<qulonglong>(event.tick));
    map.insert(QStringLiteral("tickText"), QString::number(event.tick));
    map.insert(QStringLiteral("elapsedSeconds"), record.elapsedSeconds);
    map.insert(QStringLiteral("objectId"), QVariant::fromValue<qulonglong>(event.objectId));
    map.insert(QStringLiteral("objectIdText"), QString::number(event.objectId));
    map.insert(QStringLiteral("hasObjectId"), eventHasObjectId(event.kind));
    map.insert(QStringLiteral("x"), event.x);
    map.insert(QStringLiteral("y"), event.y);
    map.insert(QStringLiteral("hasLocation"), eventHasLocation(event.kind));
    map.insert(QStringLiteral("mass"), event.mass);
    map.insert(QStringLiteral("radius"), event.radius);
    map.insert(QStringLiteral("details"), eventDetails(event));
    return map;
}

QJsonObject ViewerEventLog::eventJson(const Record &record) const
{
    const galactic::Event &event = record.event;
    const QString sequenceText = QString::number(record.sequence);
    const QString tickText = QString::number(event.tick);
    const QString objectText = QString::number(event.objectId);
    QJsonObject object;
    object.insert(QStringLiteral("type"), QStringLiteral("event"));
    object.insert(QStringLiteral("sequence"), exactInteger(record.sequence, sequenceText));
    object.insert(QStringLiteral("sequenceText"), sequenceText);
    object.insert(QStringLiteral("kind"), QString::fromLatin1(galactic::eventKindName(event.kind)));
    object.insert(QStringLiteral("kindId"), int(event.kind));
    object.insert(QStringLiteral("tick"), exactInteger(event.tick, tickText));
    object.insert(QStringLiteral("tickText"), tickText);
    object.insert(QStringLiteral("elapsedSeconds"), record.elapsedSeconds);
    object.insert(QStringLiteral("objectId"), exactInteger(event.objectId, objectText));
    object.insert(QStringLiteral("objectIdText"), objectText);
    object.insert(QStringLiteral("hasObjectId"), eventHasObjectId(event.kind));
    object.insert(QStringLiteral("x"), event.x);
    object.insert(QStringLiteral("y"), event.y);
    object.insert(QStringLiteral("hasLocation"), eventHasLocation(event.kind));
    object.insert(QStringLiteral("mass"), event.mass);
    object.insert(QStringLiteral("radius"), event.radius);
    object.insert(QStringLiteral("details"), QJsonObject::fromVariantMap(eventDetails(event)));
    return object;
}

QVariantMap ViewerEventLog::gapMap(const Record &record) const
{
    const quint64 missing = record.sequenceTo - record.sequence;
    QVariantMap map;
    map.insert(QStringLiteral("type"), QStringLiteral("gap"));
    map.insert(QStringLiteral("fromSequence"), QVariant::fromValue<qulonglong>(record.sequence));
    map.insert(QStringLiteral("fromSequenceText"), QString::number(record.sequence));
    map.insert(QStringLiteral("toSequence"), QVariant::fromValue<qulonglong>(record.sequenceTo));
    map.insert(QStringLiteral("toSequenceText"), QString::number(record.sequenceTo));
    map.insert(QStringLiteral("missingCount"), QVariant::fromValue<qulonglong>(missing));
    map.insert(QStringLiteral("missingCountText"), QString::number(missing));
    map.insert(QStringLiteral("tick"), QVariant::fromValue<qulonglong>(record.event.tick));
    map.insert(QStringLiteral("tickText"), QString::number(record.event.tick));
    map.insert(QStringLiteral("elapsedSeconds"), record.elapsedSeconds);
    map.insert(QStringLiteral("elapsedText"), elapsedText(record.elapsedSeconds));
    return map;
}

QJsonObject ViewerEventLog::gapJson(const Record &record) const
{
    const quint64 missing = record.sequenceTo - record.sequence;
    const QString fromText = QString::number(record.sequence);
    const QString toText = QString::number(record.sequenceTo);
    const QString missingText = QString::number(missing);
    const QString tickText = QString::number(record.event.tick);
    QJsonObject object;
    object.insert(QStringLiteral("type"), QStringLiteral("gap"));
    object.insert(QStringLiteral("fromSequence"), exactInteger(record.sequence, fromText));
    object.insert(QStringLiteral("fromSequenceText"), fromText);
    object.insert(QStringLiteral("toSequence"), exactInteger(record.sequenceTo, toText));
    object.insert(QStringLiteral("toSequenceText"), toText);
    object.insert(QStringLiteral("missingCount"), exactInteger(missing, missingText));
    object.insert(QStringLiteral("missingCountText"), missingText);
    object.insert(QStringLiteral("tick"), exactInteger(record.event.tick, tickText));
    object.insert(QStringLiteral("tickText"), tickText);
    object.insert(QStringLiteral("elapsedSeconds"), record.elapsedSeconds);
    object.insert(QStringLiteral("elapsedText"), elapsedText(record.elapsedSeconds));
    return object;
}

bool ViewerEventLog::commitRecords(const std::vector<Record> &records)
{
    if (records.empty())
        return false;
    for (const Record &record : records) {
        if (record.type == Record::Type::Gap) {
            gaps_.append(gapMap(record));
            writeLine(gapJson(record));
        } else {
            events_.append(eventMap(record));
            writeLine(eventJson(record));
        }
    }
    flushFile();
    ++revision_;
    return true;
}

void ViewerEventLog::beginSeekDrain(const galactic::World &world, DrainState &state) const
{
    state = DrainState{};
    state.cursor = world.eventCursor();
    state.accountedThrough = seenThrough_;
}

void ViewerEventLog::drainSeek(const galactic::World &world, DrainState &state) const
{
    if (!active_)
        return;
    drainInto(world, state);
}

bool ViewerEventLog::commitSeek(DrainState &state)
{
    if (!active_) {
        state.pending.clear();
        return false;
    }
    const bool changed = commitRecords(state.pending);
    state.pending.clear();
    if (state.accountedThrough > seenThrough_)
        seenThrough_ = state.accountedThrough;
    return changed;
}

void ViewerEventLog::drain(const galactic::World &world, std::uint64_t &cursor)
{
    if (!active_)
        return;
    if (world.eventCursor() == cursor)
        return;
    DrainState state;
    state.cursor = cursor;
    state.accountedThrough = seenThrough_;
    drainInto(world, state);
    cursor = state.cursor;
    if (!state.pending.empty() || state.accountedThrough != seenThrough_) {
        commitRecords(state.pending);
        if (state.accountedThrough > seenThrough_)
            seenThrough_ = state.accountedThrough;
    }
}

void ViewerEventLog::drainInto(const galactic::World &world, DrainState &state) const
{
    const std::uint64_t end = world.eventCursor();
    if (end <= state.cursor)
        return;

    const std::uint64_t retained = static_cast<std::uint64_t>(world.events().size());
    const std::uint64_t oldest = end > retained ? end - retained : 0;

    // Events between the old cursor and the oldest retained event were dropped
    // by the bounded core log before this drain. Record the unseen part once.
    if (state.cursor < oldest && state.accountedThrough < oldest) {
        const std::uint64_t gapStart = std::max(state.cursor, state.accountedThrough);
        if (gapStart < oldest) {
            Record gap;
            gap.type = Record::Type::Gap;
            gap.sequence = gapStart;
            gap.sequenceTo = oldest;
            gap.event.tick = world.tick();
            gap.elapsedSeconds = double(world.tick()) * galactic::kFixedTimestepSeconds;
            state.pending.push_back(gap);
        }
    }

    const std::uint64_t from = std::max(state.cursor, oldest);
    if (from < end) {
        const std::vector<galactic::Event> fresh = world.eventsSince(state.cursor);
        const std::uint64_t start = std::max(from, state.accountedThrough);
        for (std::uint64_t sequence = start; sequence < end; ++sequence) {
            const std::uint64_t index = sequence - from;
            if (index >= fresh.size())
                break;
            Record record;
            record.type = Record::Type::Event;
            record.sequence = sequence;
            record.event = fresh[static_cast<std::size_t>(index)];
            // Fixed-step Viewer runs always advance at the core timestep.
            record.elapsedSeconds =
                double(record.event.tick) * galactic::kFixedTimestepSeconds;
            state.pending.push_back(record);
        }
    }

    if (end > state.accountedThrough)
        state.accountedThrough = end;
    state.cursor = end;
}
