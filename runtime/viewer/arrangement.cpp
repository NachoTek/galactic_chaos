#include "arrangement.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace galactic {

namespace {

bool sameId(const DisplayRect &a, const DisplayRect &b)
{
    return a.id == b.id;
}

bool sameRect(const DisplayRect &a, const DisplayRect &b)
{
    return sameId(a, b) && a.x == b.x && a.y == b.y && a.width == b.width
        && a.height == b.height && a.devicePixelRatio == b.devicePixelRatio;
}

double normalizeDpr(double dpr)
{
    if (!std::isfinite(dpr))
        return 1.0;
    return dpr >= 1.5 ? 2.0 : 1.0;
}

std::vector<DisplayRect> stationaryWithout(const std::vector<DisplayRect> &outputs,
                                           const std::string &id)
{
    std::vector<DisplayRect> stationary;
    stationary.reserve(outputs.size());
    for (const DisplayRect &o : outputs) {
        if (o.id != id)
            stationary.push_back(o);
    }
    return stationary;
}

// Tie order for equal Euclidean displacement: horizontal moves before
// vertical, then left, right, above, below. Diagonals follow deterministically.
int directionRank(double dx, double dy)
{
    if (dy == 0.0 && dx < 0.0)
        return 0; // left
    if (dy == 0.0 && dx > 0.0)
        return 1; // right
    if (dx == 0.0 && dy < 0.0)
        return 2; // above
    if (dx == 0.0 && dy > 0.0)
        return 3; // below
    return 4;
}

} // namespace

Arrangement::Arrangement()
{
    committed_.push_back(DisplayRect{"V1", 0.0, 0.0, 1920.0, 1080.0, 1.0});
    provisional_ = committed_;
}

const DisplayRect *Arrangement::findCommitted(const std::string &id) const
{
    for (const DisplayRect &o : committed_) {
        if (o.id == id)
            return &o;
    }
    return nullptr;
}

const DisplayRect *Arrangement::findProvisional(const std::string &id) const
{
    for (const DisplayRect &o : provisional_) {
        if (o.id == id)
            return &o;
    }
    return nullptr;
}

double Arrangement::clampSize(double size)
{
    if (!std::isfinite(size))
        return kMinSize;
    return std::min(kMaxSize, std::max(kMinSize, size));
}

std::string Arrangement::nextId(const std::vector<DisplayRect> &outputs)
{
    for (int i = 1; i <= kMaxOutputs; ++i) {
        const std::string candidate = "V" + std::to_string(i);
        bool used = false;
        for (const DisplayRect &o : outputs) {
            if (o.id == candidate) {
                used = true;
                break;
            }
        }
        if (!used)
            return candidate;
    }
    return {};
}

void Arrangement::syncProvisional()
{
    provisional_ = committed_;
    dragging_ = false;
    draggingId_.clear();
}

Arrangement::EditResult Arrangement::describeEdit(const std::vector<DisplayRect> &previousDisplay,
                                                  bool settledChanged,
                                                  std::optional<DisplayRect> output) const
{
    EditResult result{true, settledChanged, std::move(output), {}};
    auto &displayed = result.displayed;
    displayed.orderChanged = !std::equal(previousDisplay.begin(), previousDisplay.end(),
                                         provisional_.begin(), provisional_.end(), sameId);
    for (const DisplayRect &row : provisional_) {
        const auto previous = std::find_if(previousDisplay.begin(), previousDisplay.end(),
                                           [&](const DisplayRect &old) { return sameId(old, row); });
        if (previous == previousDisplay.end())
            displayed.inserted.push_back(row);
        else if (!sameRect(*previous, row))
            displayed.updated.push_back(row);
    }
    for (const DisplayRect &old : previousDisplay) {
        if (!findProvisional(old.id))
            displayed.removed.push_back(old.id);
    }
    return result;
}

bool Arrangement::overlaps(const DisplayRect &a, const DisplayRect &b)
{
    // Strict: flush (seam-sharing) edges are not an overlap.
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height
        && b.y < a.y + a.height;
}

void Arrangement::snapToEdges(const std::vector<DisplayRect> &stationary, DisplayRect &moved)
{
    // Collect every flush-edge candidate within the snap distance and keep
    // the nearest, per axis. Deterministic regardless of iteration order.
    double bestX = moved.x;
    double bestDx = std::numeric_limits<double>::max();
    double bestY = moved.y;
    double bestDy = std::numeric_limits<double>::max();
    for (const DisplayRect &other : stationary) {
        if (other.id == moved.id)
            continue;
        const double xCandidates[] = {
            other.x,                            // left edges flush
            other.x - moved.width,              // my right edge to its left edge
            other.x + other.width,              // my left edge to its right edge
            other.x + other.width - moved.width // right edges flush
        };
        for (const double candidate : xCandidates) {
            const double d = std::abs(moved.x - candidate);
            if (d <= kSnapDistance && d < bestDx) {
                bestDx = d;
                bestX = candidate;
            }
        }
        const double yCandidates[] = {
            other.y,
            other.y - moved.height,
            other.y + other.height,
            other.y + other.height - moved.height
        };
        for (const double candidate : yCandidates) {
            const double d = std::abs(moved.y - candidate);
            if (d <= kSnapDistance && d < bestDy) {
                bestDy = d;
                bestY = candidate;
            }
        }
    }
    moved.x = bestX;
    moved.y = bestY;
}

DisplayRect Arrangement::nearestValidPlacement(const std::vector<DisplayRect> &stationary,
                                               const DisplayRect &desired)
{
    std::vector<double> xs;
    std::vector<double> ys;
    xs.reserve(1 + stationary.size() * 4);
    ys.reserve(1 + stationary.size() * 4);
    xs.push_back(desired.x);
    ys.push_back(desired.y);
    for (const DisplayRect &other : stationary) {
        xs.push_back(other.x);
        xs.push_back(other.x - desired.width);
        xs.push_back(other.x + other.width);
        xs.push_back(other.x + other.width - desired.width);
        ys.push_back(other.y);
        ys.push_back(other.y - desired.height);
        ys.push_back(other.y + other.height);
        ys.push_back(other.y + other.height - desired.height);
    }

    bool found = false;
    double bestDist2 = std::numeric_limits<double>::infinity();
    int bestRank = std::numeric_limits<int>::max();
    DisplayRect best = desired;
    constexpr double kTieEpsilon = 1.0e-9;

    for (const double cx : xs) {
        for (const double cy : ys) {
            DisplayRect candidate = desired;
            candidate.x = cx;
            candidate.y = cy;
            bool valid = true;
            for (const DisplayRect &other : stationary) {
                if (overlaps(candidate, other)) {
                    valid = false;
                    break;
                }
            }
            if (!valid)
                continue;

            const double dx = cx - desired.x;
            const double dy = cy - desired.y;
            const double dist2 = dx * dx + dy * dy;
            const int rank = directionRank(dx, dy);
            bool better = false;
            if (!found) {
                better = true;
            } else if (dist2 < bestDist2 - kTieEpsilon) {
                better = true;
            } else if (std::abs(dist2 - bestDist2) <= kTieEpsilon) {
                if (rank != bestRank) {
                    better = rank < bestRank;
                } else if (cx != best.x) {
                    better = cx < best.x;
                } else if (cy != best.y) {
                    better = cy < best.y;
                }
            }
            if (better) {
                found = true;
                best = candidate;
                bestDist2 = dist2;
                bestRank = rank;
            }
        }
    }
    return found ? best : desired;
}

Arrangement::EditResult Arrangement::addOutput()
{
    if (committed_.size() >= static_cast<std::size_t>(kMaxOutputs))
        return {};
    const std::string id = nextId(committed_);
    if (id.empty())
        return {};

    double maxX = 0.0;
    for (const DisplayRect &o : committed_)
        maxX = std::max(maxX, o.x + o.width);

    // Cascade right of the current union so the new output is born visible.
    DisplayRect created{id, maxX + 120.0, 0.0, 1920.0, 1080.0, 1.0};
    created = nearestValidPlacement(committed_, created);
    const auto previousDisplay = provisional_;
    committed_.push_back(created);
    syncProvisional();
    return describeEdit(previousDisplay, true, created);
}

Arrangement::EditResult Arrangement::removeOutput(const std::string &id)
{
    for (std::size_t i = 0; i < committed_.size(); ++i) {
        if (committed_[i].id != id)
            continue;
        const auto previousDisplay = provisional_;
        committed_.erase(committed_.begin() + static_cast<std::ptrdiff_t>(i));
        syncProvisional();
        return describeEdit(previousDisplay, true);
    }
    return {};
}

Arrangement::EditResult Arrangement::resizeOutput(const std::string &id, double width,
                                                  double height, double dpr)
{
    const DisplayRect *current = findCommitted(id);
    if (!current)
        return {};
    DisplayRect moved = *current;
    moved.width = clampSize(width);
    moved.height = clampSize(height);
    moved.devicePixelRatio = normalizeDpr(dpr);
    const std::vector<DisplayRect> stationary = stationaryWithout(committed_, id);
    moved = nearestValidPlacement(stationary, moved);
    const auto previousDisplay = provisional_;
    const bool settledChanged = !sameRect(*current, moved);
    committed_[current - committed_.data()] = moved;
    syncProvisional();
    return describeEdit(previousDisplay, settledChanged, moved);
}

Arrangement::EditResult Arrangement::toggleOrientation(const std::string &id)
{
    const DisplayRect *current = findCommitted(id);
    if (!current)
        return {};
    return resizeOutput(id, current->height, current->width, current->devicePixelRatio);
}

Arrangement::EditResult Arrangement::setOutputs(const std::vector<DisplayRect> &outputs)
{
    std::vector<DisplayRect> next;
    next.reserve(std::min<std::size_t>(outputs.size(), kMaxOutputs));

    for (const DisplayRect &raw : outputs) {
        if (next.size() >= static_cast<std::size_t>(kMaxOutputs))
            break;
        if (!std::isfinite(raw.x) || !std::isfinite(raw.y) || !std::isfinite(raw.width)
            || !std::isfinite(raw.height))
            continue;
        if (raw.width <= 0.0 || raw.height <= 0.0)
            continue;

        DisplayRect o = raw;
        o.width = clampSize(o.width);
        o.height = clampSize(o.height);
        o.devicePixelRatio = normalizeDpr(o.devicePixelRatio);

        // Unique, non-empty ids in V<n> form, repaired in authoring order.
        bool idUsed = false;
        for (const DisplayRect &r : next) {
            if (r.id == o.id) {
                idUsed = true;
                break;
            }
        }
        if (o.id.empty() || idUsed)
            o.id = nextId(next);

        // Earlier entries stay stationary; this entry moves to the nearest
        // valid placement when it overlaps one of them.
        o = nearestValidPlacement(next, o);
        next.push_back(o);
    }

    if (next.empty())
        return {};
    const auto previousDisplay = provisional_;
    const bool settledChanged = !std::equal(committed_.begin(), committed_.end(),
                                            next.begin(), next.end(), sameRect);
    committed_ = std::move(next);
    syncProvisional();
    return describeEdit(previousDisplay, settledChanged);
}

Arrangement::EditResult Arrangement::dragOutput(const std::string &id, double x, double y)
{
    const DisplayRect *current = findCommitted(id);
    if (!current || !std::isfinite(x) || !std::isfinite(y))
        return {};

    const auto previousDisplay = provisional_;
    DisplayRect moved = *current;
    if (!dragging_ || draggingId_ != id) {
        provisional_ = committed_;
        dragging_ = true;
        draggingId_ = moved.id;
    }

    // Whole logical pixels only: keeps drag commits stable and the publish
    // projection free of sub-pixel churn.
    moved.x = std::round(x);
    moved.y = std::round(y);
    snapToEdges(stationaryWithout(committed_, moved.id), moved);
    provisional_[current - committed_.data()] = moved;
    return describeEdit(previousDisplay, false, moved);
}

Arrangement::EditResult Arrangement::dropOutput(const std::string &id)
{
    const DisplayRect *current = findCommitted(id);
    if (!current)
        return {};
    if (!dragging_)
        return {true, false, *current, {}};
    if (draggingId_ != id)
        return {};

    const auto previousDisplay = provisional_;
    const auto index = current - committed_.data();
    const DisplayRect resolved =
        nearestValidPlacement(stationaryWithout(committed_, id), provisional_[index]);
    const bool settledChanged = !sameRect(*current, resolved);
    committed_[index] = resolved;
    syncProvisional();
    return describeEdit(previousDisplay, settledChanged, resolved);
}

Arrangement::EditResult Arrangement::cancelDrag(const std::string &id)
{
    if (!dragging_ || draggingId_ != id)
        return {};
    const auto previousDisplay = provisional_;
    const DisplayRect restored = *findCommitted(id);
    syncProvisional();
    return describeEdit(previousDisplay, false, restored);
}

} // namespace galactic
