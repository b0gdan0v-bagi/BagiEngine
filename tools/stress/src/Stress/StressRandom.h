#pragma once

#include <BECore/Random/Rng.h>
#include <cstdint>

namespace BECore::Stress {

    /// A number that depends on the index and the salt alone, never on what was asked before it. Salts tell the streams apart, so the
    /// properties of one object do not follow each other. Never `std::rand` or the `std::` distributions: the numbers must not differ
    /// between standard libraries.
    inline uint64_t Hash(uint32_t index, uint64_t salt) {
        constexpr uint64_t kSaltShift = 8;
        return Rng((static_cast<uint64_t>(index) << kSaltShift) ^ salt).At(1);
    }

    /// A value of the hash of (@p index, @p salt) in [0, 1)
    inline float Unit(uint32_t index, uint64_t salt) {
        constexpr uint64_t kBits = 24;
        constexpr uint64_t kWord = 64;
        return static_cast<float>(Hash(index, salt) >> (kWord - kBits)) / static_cast<float>(1ULL << kBits);
    }

    inline float Between(float low, float high, float unit) {
        return low + (high - low) * unit;
    }

}  // namespace BECore::Stress
