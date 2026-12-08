#pragma once

#include <cstdint>

namespace BECore {

    /// The odd constant (2^64 over the golden ratio) that steps the state of SplitMix64
    inline constexpr uint64_t kSplitMix64Step = 0x9E3779B97F4A7C15ull;

    /// The finalizer of SplitMix64 (Vigna): the output of one state. Saved replays (`Rng`) and particle pictures depend on the exact
    /// result, so it never changes
    [[nodiscard]] constexpr uint64_t SplitMix64Finalize(uint64_t z) {
        constexpr uint64_t kFirstMultiplier = 0xBF58476D1CE4E5B9ull;
        constexpr uint64_t kSecondMultiplier = 0x94D049BB133111EBull;
        constexpr int kFirstShift = 30;
        constexpr int kSecondShift = 27;
        constexpr int kLastShift = 31;
        z = (z ^ (z >> kFirstShift)) * kFirstMultiplier;
        z = (z ^ (z >> kSecondShift)) * kSecondMultiplier;
        return z ^ (z >> kLastShift);
    }

}  // namespace BECore
