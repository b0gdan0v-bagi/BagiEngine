#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

/// The decimal numbers of a frozen step: what it writes must not carry the error of a binary fraction
namespace BECore::Migrate {

    /// Longest text ExactDecimal::Parse reads, and the largest power of ten it names: far past any position, and they bound the
    /// digits a subtraction of a file nobody trusts may have to line up
    inline constexpr size_t kMaxDecimalTextBytes = 1024;
    inline constexpr int32_t kMaxDecimalExponent = 1000;

    /**
     * @brief A finite decimal number, read, subtracted and written as Python's `Decimal` does in its default context
     *
     * A parsed number keeps all its digits; a difference keeps 28 significant ones, rounded half to even.
     */
    class ExactDecimal {
    public:
        /// Digits with an optional sign, point and exponent; underscores and the whitespace around them are dropped. Nothing for
        /// any other text, an infinity or NaN included, and for one past the two bounds above
        [[nodiscard]] static Optional<ExactDecimal> Parse(StringView text);

        [[nodiscard]] ExactDecimal operator-(const ExactDecimal& other) const;

        /// Zero of either sign
        [[nodiscard]] bool IsZero() const;
        /// The nearest double; an infinity or zero past its range
        [[nodiscard]] double ToDouble() const;
        /// No exponent and no trailing zeros of a fraction; zero is `0` whatever its sign
        [[nodiscard]] String ToPlainText() const;

    private:
        ExactDecimal(bool negative, String digits, int32_t exponent);

        String _digits;  ///< The coefficient, without leading zeros; `0` for zero
        int32_t _exponent = 0;
        bool _negative = false;
    };

}  // namespace BECore::Migrate
