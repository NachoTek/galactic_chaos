// Deterministic seeded PRNG (SplitMix64) for the headless simulation core.
// No Qt, no <random> engine whose implementation may vary between stdlibs.
#pragma once

#include <cstdint>

namespace galactic {

class Rng {
public:
    explicit Rng(std::uint64_t seed) : state_(seed) {}

    std::uint64_t nextU64()
    {
        state_ += 0x9e3779b97f4a7c15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }

    // Uniform in [0, 1).
    double nextDouble() { return static_cast<double>(nextU64() >> 11) * (1.0 / 9007199254740992.0); }

    double range(double lo, double hi) { return lo + (hi - lo) * nextDouble(); }

    std::uint64_t nextBounded(std::uint64_t bound)
    {
        return bound == 0 ? 0 : nextU64() % bound;
    }

    std::uint64_t seed() const { return state_; }
    void reseed(std::uint64_t seed) { state_ = seed; }

private:
    std::uint64_t state_;
};

} // namespace galactic
