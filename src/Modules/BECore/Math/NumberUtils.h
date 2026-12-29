#pragma once

#include <BECore/Assert/AssertMacros.h>
#include <BECore/Types/Types.h>
#include <EASTL/algorithm.h>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>

namespace BECore {

    // The number of characters of `v` in decimal, the minus sign of a negative one included
    [[deprecated("use Format(...).size()")]] [[nodiscard]] constexpr size_t CountDigits(int v) {
        size_t count = (v < 0) ? 1 : 0;
        unsigned int n = (v < 0) ? static_cast<unsigned int>(-static_cast<long long>(v)) : static_cast<unsigned int>(v);

        // A cascade of comparisons: faster than a loop or log10
        if (n < 10) {
            return count + 1;
        }
        if (n < 100) {
            return count + 2;
        }
        if (n < 1000) {
            return count + 3;
        }
        if (n < 10000) {
            return count + 4;
        }
        if (n < 100000) {
            return count + 5;
        }
        if (n < 1000000) {
            return count + 6;
        }
        if (n < 10000000) {
            return count + 7;
        }
        if (n < 100000000) {
            return count + 8;
        }
        if (n < 1000000000) {
            return count + 9;
        }
        return count + 10;
    }

    /// The first multiple of @p alignment, a power of two, at or above @p value. A result over the largest `T` wraps around
    template <std::unsigned_integral T>
    [[nodiscard]] constexpr T AlignUp(T value, T alignment) {
        ASSERT(std::has_single_bit(alignment));
        const T mask = static_cast<T>(alignment - 1);
        return static_cast<T>(static_cast<T>(value + mask) & static_cast<T>(~mask));
    }

    /// @p value in @p low..@p high, or @p fallback, which the range does not limit, when it is not a finite number
    [[nodiscard]] inline float ClampFinite(float value, float low, float high, float fallback) {
        return std::isfinite(value) ? eastl::clamp(value, low, high) : fallback;
    }

    /// @p value, or @p fallback when it is not a finite number
    [[nodiscard]] inline float FiniteOr(float value, float fallback) {
        return std::isfinite(value) ? value : fallback;
    }

    [[nodiscard]] inline bool IsFiniteAndNotNegative(float value) {
        return std::isfinite(value) && value >= 0.0f;
    }

    [[nodiscard]] inline bool IsFiniteAndPositive(float value) {
        return std::isfinite(value) && value > 0.0f;
    }

    /// @p value, or zero for one that is not finite: what a field read from a file goes through before it is counted with
    [[nodiscard]] inline float FiniteOrZero(float value) {
        return FiniteOr(value, 0.0f);
    }

    template <typename T, typename Seed>
    void HashCombine(Seed& seed, const T& v) {
        // The mix of boost::hash_combine. 2^32 / phi whatever the width of Seed: another width would move every combined hash
        constexpr uint32_t kGoldenRatio = 0x9e3779b9;
        constexpr int kLeftShift = 6;
        constexpr int kRightShift = 2;
        seed ^= static_cast<Seed>(eastl::hash<T>{}(v)) + static_cast<Seed>(kGoldenRatio) + (seed << kLeftShift) + (seed >> kRightShift);
    }

}  // namespace BECore
