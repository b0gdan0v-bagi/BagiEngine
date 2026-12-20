#pragma once

#include <BECore/Random/SplitMix64.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The independent streams of numbers one particle draws at birth: the same particle asks each stream for its own number.
    /// A new stream goes at the end: the position in the enum is part of the hash, so the others keep their numbers
    CORE_ENUM(ParticleStream, uint8_t, Lifetime, Angle, Speed, SizeJitter, RotationJitter, ShapeA, ShapeB, StartFrame, Azimuth)

    /**
     * @brief A random number that is a pure function of (seed, serial, stream): no state, no order, the same on every platform.
     *
     * `std::uniform_*` and `rand` differ between standard libraries and depend on how many numbers were drawn before, so a particle
     * would look different after a pause, a lower frame rate or on another platform. Here particle number n always gets the same values
     * for a seed, whatever else happened. The mixer is `SplitMix64Finalize`.
     */
    namespace ParticleRandom {

        inline constexpr int kUnitBits = 24;                           ///< a float holds 24 bits of fraction exactly
        inline constexpr int kUnitShift = 64 - kUnitBits;              ///< the top bits of the hash are the best mixed
        inline constexpr float kUnitScale = 1.0f / (1u << kUnitBits);  ///< the top bits times this are in [0, 1)

        /// One step of splitmix64 from @p x
        [[nodiscard]] constexpr uint64_t SplitMix64(uint64_t x) {
            return SplitMix64Finalize(x + kSplitMix64Step);
        }

        /// The 64 bits of particle @p serial of @p seed for @p stream
        [[nodiscard]] constexpr uint64_t Hash(uint32_t seed, uint64_t serial, ParticleStream stream) {
            const uint64_t streamKey = (static_cast<uint64_t>(stream) + 1u) * kSplitMix64Step;
            return SplitMix64(SplitMix64(SplitMix64(seed) ^ serial) ^ streamKey);
        }

        /// A float in [0, 1) from the same inputs
        [[nodiscard]] constexpr float Unit(uint32_t seed, uint64_t serial, ParticleStream stream) {
            return static_cast<float>(Hash(seed, serial, stream) >> kUnitShift) * kUnitScale;
        }

    }  // namespace ParticleRandom

}  // namespace BECore
