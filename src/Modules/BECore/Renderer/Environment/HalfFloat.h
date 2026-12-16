#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

namespace BECore {

    /// The largest finite half float: what `FloatToHalf` clamps to
    constexpr float kHalfMax = 65504.0f;

    namespace HalfDetails {
        constexpr uint32_t kFloatMantissaBits = 23;
        constexpr uint32_t kFloatExponentMask = 0xFF;
        constexpr uint32_t kFloatMantissaMask = 0x7FFFFF;
        constexpr int kFloatBias = 127;
        constexpr uint32_t kHalfMantissaBits = 10;
        constexpr uint32_t kHalfMantissaMask = 0x3FF;
        constexpr uint32_t kHalfExponentMask = 0x1F;
        constexpr int kHalfBias = 15;
        constexpr uint16_t kHalfSign = 0x8000;
        constexpr uint16_t kHalfMaxBits = 0x7BFF;
        constexpr uint32_t kMantissaShift = kFloatMantissaBits - kHalfMantissaBits;
        constexpr uint32_t kImplicitOne = 0x800000;
        constexpr uint32_t kSignShift = 16;
        /// The first value that rounds to infinity: the largest half plus half its last place
        constexpr float kOverflowLimit = 65520.0f;
        /// The least half float is 2^-24: a subnormal's mantissa counts that
        constexpr float kSubnormalUnit = 1.0f / 16777216.0f;
        constexpr uint32_t kHalfExponentShift = kHalfMantissaBits;

        /// The right shift of @p mantissa by @p shift bits, rounded to nearest, ties to even
        [[nodiscard]] constexpr uint32_t ShiftRoundEven(uint32_t mantissa, uint32_t shift) {
            const uint32_t kept = mantissa >> shift;
            const uint32_t rest = mantissa & ((1u << shift) - 1u);
            const uint32_t half = 1u << (shift - 1u);
            return rest > half || (rest == half && (kept & 1u) != 0) ? kept + 1u : kept;
        }
    }  // namespace HalfDetails

    /// The half float (IEEE binary16, as the bits of a `uint16_t`) nearest to @p value, ties to even. A value beyond the finite range, an
    /// infinity too, is the largest finite half of its sign (a bright sun must not become infinite in a texture); NaN is 0.
    [[nodiscard]] inline uint16_t FloatToHalf(float value) {
        using namespace HalfDetails;
        if (std::isnan(value)) {
            return 0;
        }
        const uint32_t bits = std::bit_cast<uint32_t>(value);
        const uint16_t sign = static_cast<uint16_t>((bits >> kSignShift) & kHalfSign);
        if (std::abs(value) >= kOverflowLimit) {
            return static_cast<uint16_t>(sign | kHalfMaxBits);
        }
        const int exponent = static_cast<int>((bits >> kFloatMantissaBits) & kFloatExponentMask) - kFloatBias + kHalfBias;
        const uint32_t mantissa = bits & kFloatMantissaMask;
        if (exponent >= 1) {
            // A carry out of the mantissa goes into the exponent, which is the right rounding; the overflow limit above keeps it finite
            const uint32_t half = (static_cast<uint32_t>(exponent) << kHalfExponentShift) + ShiftRoundEven(mantissa, kMantissaShift);
            return static_cast<uint16_t>(sign | half);
        }
        // A subnormal half (or a tie that rounds to zero): the implicit one is made explicit and the mantissa shifted down. Below 2^-25 no
        // rounding reaches the least half
        const int shift = static_cast<int>(kMantissaShift) + 1 - exponent;
        if (shift > static_cast<int>(kFloatMantissaBits) + 1) {
            return sign;
        }
        return static_cast<uint16_t>(sign | ShiftRoundEven(mantissa | kImplicitOne, static_cast<uint32_t>(shift)));
    }

    /// The float of a half float, exactly: infinity and NaN keep their kind
    [[nodiscard]] inline float HalfToFloat(uint16_t half) {
        using namespace HalfDetails;
        const uint32_t signBit = (static_cast<uint32_t>(half) & kHalfSign) << kSignShift;
        const uint32_t exponent = (half >> kHalfMantissaBits) & kHalfExponentMask;
        const uint32_t mantissa = half & kHalfMantissaMask;
        if (exponent == 0) {
            const float magnitude = static_cast<float>(mantissa) * kSubnormalUnit;
            return std::bit_cast<float>(signBit | std::bit_cast<uint32_t>(magnitude));
        }
        if (exponent == kHalfExponentMask) {
            return std::bit_cast<float>(signBit | (kFloatExponentMask << kFloatMantissaBits) | (mantissa << kMantissaShift));
        }
        const uint32_t floatExponent = exponent + static_cast<uint32_t>(kFloatBias - kHalfBias);
        return std::bit_cast<float>(signBit | (floatExponent << kFloatMantissaBits) | (mantissa << kMantissaShift));
    }

}  // namespace BECore
