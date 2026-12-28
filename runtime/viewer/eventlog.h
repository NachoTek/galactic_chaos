// runtime/viewer/eventlog.h — append-only per-run Single-window event log (#59).
//
// One run (launch or reseed) writes one JSON Lines file: a run header with the
// seed, scene, density, effective simulation settings, build revision and
// physics version, followed by ordered event records. A gap record marks
// events dropped by the bounded core log before they could be drained.
//
// The log tracks each event's stream sequence number. Events are committed
// only once, even when a backward seek replays a previously visited interval.
// A seek drains its candidate World into pending records so cancellation or
// failure discards them together with the candidate Frame.
#pragma once

#include "core/events.h"

#include <QFile>
#include <QJsonObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace galactic {
class World;
}

class ViewerEventLog
{
public:
    struct Record
    {
        enum class Type { Event, Gap };

        Type type = Type::Event;
        std::uint64_t sequence = 0;
        std::uint64_t sequenceTo = 0; // Gap only: exclusive upper bound.
        galactic::Event event{};
        double elapsedSeconds = 0.0;
    };

    // Per-World drain position while a seek candidate advances.
    struct DrainState
    {
        std::uint64_t cursor = 0;
        std::uint64_t accountedThrough = 0;
        std::vector<Record> pending;
    };

    ViewerEventLog() = default;
    ~ViewerEventLog() { endRun(); }

    void beginRun(const QString &directory, const QJsonObject &header,
                  const QString &seedText);
    void beginRunAt(const QString &directory, const QJsonObject &header,
                    const QString &seedText, const QString &timestamp);
    void endRun();

    bool active() const { return active_; }
    QString path() const { return path_; }
    QString error() const { return error_; }
    QVariantList events() const { return events_; }
    QVariantList eventsSince(qsizetype offset) const
    {
        return events_.sliced(std::clamp(offset, qsizetype{0}, events_.size()));
    }
    QVariantList gaps() const { return gaps_; }
    int gapCount() const { return int(gaps_.size()); }
    quint64 revision() const { return revision_; }

    void beginSeekDrain(const galactic::World &world, DrainState &state) const;
    void drainSeek(const galactic::World &world, DrainState &state) const;
    bool commitSeek(DrainState &state);
    void discardSeek(DrainState &state) const { state = DrainState{}; }

    // Drain events appended to an authoritative run World and commit them.
    void drain(const galactic::World &world, std::uint64_t &cursor);

private:
    void drainInto(const galactic::World &world, DrainState &state) const;
    bool commitRecords(const std::vector<Record> &records);
    void writeLine(const QJsonObject &object);
    void flushFile();
    void setError(const QString &error, bool bumpRevision);

    QVariantMap eventMap(const Record &record) const;
    QJsonObject eventJson(const Record &record) const;
    QVariantMap gapMap(const Record &record) const;
    QJsonObject gapJson(const Record &record) const;

    bool active_ = false;
    QString path_;
    QString error_;
    QFile file_;
    bool fileOpen_ = false;
    QVariantList events_;
    QVariantList gaps_;
    std::uint64_t seenThrough_ = 0;
    quint64 revision_ = 0;
};
