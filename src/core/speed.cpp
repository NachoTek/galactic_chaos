#include "core/speed.h"

#include <cmath>
#include <cstdint>

namespace galactic {

SpeedControl::SpeedControl(double speed, double fixedTimestepSeconds)
    : speed_(1.0)
    , fixedTimestepSeconds_(fixedTimestepSeconds)
{
    setSpeed(speed);
    if (!(fixedTimestepSeconds_ > 0.0) || !std::isfinite(fixedTimestepSeconds_)) {
        fixedTimestepSeconds_ = kFixedTimestepSeconds;
    }
}

bool SpeedControl::setSpeed(double speed)
{
    if (!std::isfinite(speed) || speed < kMinSpeedMultiplier || speed > kMaxSpeedMultiplier) {
        return false;
    }
    // Only pacing changes. Nothing else is touched, so the current World state
    // remains valid and the next logical step is exactly the same step it
    // would have been at any other speed.
    speed_ = speed;
    return true;
}

int SpeedControl::advance(double realSeconds, int maxSteps)
{
    if (!(realSeconds > 0.0) || !std::isfinite(realSeconds)) {
        return 0;
    }
    if (maxSteps < 0) {
        maxSteps = 0;
    }

    accumulatorSeconds_ += realSeconds * speed_;

    // Integer step count from the accumulator; the fractional part carries over
    // so pacing does not drift.
    const double rawSteps = std::floor(accumulatorSeconds_ / fixedTimestepSeconds_);
    double steps = rawSteps;
    if (steps > static_cast<double>(maxSteps)) {
        steps = static_cast<double>(maxSteps);
        // Drop the excess rather than replaying a huge backlog after a stall.
        accumulatorSeconds_ = 0.0;
    } else {
        accumulatorSeconds_ -= steps * fixedTimestepSeconds_;
        if (accumulatorSeconds_ < 0.0) {
            accumulatorSeconds_ = 0.0;
        }
    }

    const auto count = static_cast<std::uint64_t>(steps);
    totalSteps_ += count;
    return static_cast<int>(count);
}

void SpeedControl::reset()
{
    accumulatorSeconds_ = 0.0;
}

} // namespace galactic
