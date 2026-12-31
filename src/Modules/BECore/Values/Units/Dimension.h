#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * @brief The exponents of the seven SI base units, counted in halves so that `m^0.5` is exact
     *
     * Two dimensions that are equal name the same physical quantity as far as units can tell: a torque and an energy are one.
     */
    struct Dimension {
        static constexpr size_t kBaseCount = 7;
        /// The largest magnitude an exponent may have, so a product of hostile units cannot wrap a counter
        static constexpr int32_t kMaxExponent = 32;

        /// In the order metre, kilogram, second, ampere, kelvin, mole, candela
        Array<int8_t, kBaseCount> halves{};

        /// A dimension of whole exponents, each within `kMaxExponent`
        [[nodiscard]] static constexpr Dimension Of(int32_t metre, int32_t kilogram = 0, int32_t second = 0, int32_t ampere = 0, int32_t kelvin = 0, int32_t mole = 0, int32_t candela = 0) {
            const Array<int32_t, kBaseCount> exponents{metre, kilogram, second, ampere, kelvin, mole, candela};
            Dimension dimension;
            for (size_t base = 0; base < kBaseCount; ++base) {
                dimension.halves[base] = static_cast<int8_t>(exponents[base] * 2);
            }
            return dimension;
        }

        [[nodiscard]] bool IsNone() const {
            return *this == Dimension{};
        }

        [[nodiscard]] bool operator==(const Dimension&) const = default;
    };

    /// The dimension of a product; nullopt when an exponent would pass `Dimension::kMaxExponent`
    [[nodiscard]] Optional<Dimension> MultiplyDimensions(const Dimension& left, const Dimension& right);

    /// The dimension of a quotient; nullopt as `MultiplyDimensions`
    [[nodiscard]] Optional<Dimension> DivideDimensions(const Dimension& left, const Dimension& right);

    /// @p dimension raised to @p power; nullopt when an exponent would not be a whole number of halves or would pass `Dimension::kMaxExponent`
    [[nodiscard]] Optional<Dimension> RaiseDimension(const Dimension& dimension, double power);

    /**
     * @brief The one text of a dimension, for messages; empty for none
     *
     * `ParseUnit` reads it back as the same dimension with the factor 1. The common derived units are named (`N`, `N*m`, `Pa`), anything else is spelled by the base units.
     */
    [[nodiscard]] String DimensionText(const Dimension& dimension);

}  // namespace BECore
