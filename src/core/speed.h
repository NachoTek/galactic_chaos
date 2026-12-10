// Runtime debug speed control.
//
// Speed is a *pacing* multiplier only: it decides how many fixed simulation
// steps run per second of real time. It never changes the logical timestep, so
// the sequence of logical steps - and therefore the resulting World state - is
// identical at every speed. Speed changes take effect immediately, between
// steps, and are deterministic for a given sequence of (speed, real time)
// inputs.
#pragma once

#include "core/world.h"

#include <cstdint>

namespace galactic {

// Hard bounds for the debug multiplier. Values outside are rejected so a typo
// cannot freeze or explode the scene.
inline constexpr double kMinSpeedMultiplier = 0.01;
inline constexpr double kMaxSpeedMultiplier = 1000.0;

class SpeedControl {
public:
    explicit SpeedControl(double speed = 1.0,
                          double fixedTimestepSeconds = kFixedTimestepSeconds);

    double speed() const { return speed_; }
    // Set the multiplier at runtime. Returns false (and keeps the previous
    // speed) when the value is non-finite and not inside the allowed range.
    bool setSpeed(double speed);
    double fixedTimestepSeconds() const { return fixedTimestepSeconds_; }

    // Feed the real time elapsed since the previous call. Returns how many
    // fixed logical steps are owed now, leaving the remainder in the
    // accumulator. At most maxSteps steps are returned per call; any excess is
    // dropped so a long stall cannot trigger an unbounded catch-up burst.
    int advance(double realSeconds, int maxSteps = 100000);

    // Forget the fractional remainder (e.g. after an explicit pause/resume).
    void reset();
    double accumulatorSeconds() const { return accumulatorSeconds_; }
    std::uint64_t totalSteps() const { return totalSteps_; }

private:
    double speed_ = 1.0;
    double fixedTimestepSeconds_ = kFixedTimestepSeconds;
    double accumulatorSeconds_ = 0.0;
    std::uint64_t totalSteps_ = 0;
};

} // namespace galactic
