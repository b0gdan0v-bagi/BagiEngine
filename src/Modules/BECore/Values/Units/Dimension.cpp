#include "Dimension.h"

#include <cmath>

namespace BECore {

    namespace {

        constexpr int32_t kMaxHalves = Dimension::kMaxExponent * 2;

        struct NamedDimension {
            StringView text;
            Dimension dimension;
        };

        // Each is coherent (factor 1). Torque reads `N*m` rather than `J`: an energy and a torque are one dimension, and the calculations here are mechanical
        constexpr Array<NamedDimension, 6> kNamedDimensions{{
            {"N", Dimension::Of(1, 1, -2)},
            {"N*m", Dimension::Of(2, 1, -2)},
            {"Pa", Dimension::Of(-1, 1, -2)},
            {"W", Dimension::Of(2, 1, -3)},
            {"V", Dimension::Of(2, 1, -3, -1)},
            {"Ohm", Dimension::Of(2, 1, -3, -2)},
        }};

        struct BaseSymbol {
            StringView text;
            /// The place in `Dimension::halves`
            size_t base = 0;
        };

        // The order a person writes them in: the kilogram before the metre
        constexpr Array<BaseSymbol, Dimension::kBaseCount> kBaseSymbols{{{"kg", 1}, {"m", 0}, {"s", 2}, {"A", 3}, {"K", 4}, {"mol", 5}, {"cd", 6}}};

        void AppendPower(String& out, StringView symbol, int32_t halves) {
            out.append(symbol.data(), symbol.size());
            if (halves != 2) {
                AppendFormat(out, "^{}", static_cast<double>(halves) / 2.0);
            }
        }

        Optional<Dimension> Combine(const Dimension& left, const Dimension& right, int32_t sign) {
            Dimension result;
            for (size_t base = 0; base < Dimension::kBaseCount; ++base) {
                const int32_t halves = left.halves[base] + sign * right.halves[base];
                if (halves < -kMaxHalves || halves > kMaxHalves) {
                    return std::nullopt;
                }
                result.halves[base] = static_cast<int8_t>(halves);
            }
            return result;
        }

    }  // namespace

    Optional<Dimension> MultiplyDimensions(const Dimension& left, const Dimension& right) {
        return Combine(left, right, 1);
    }

    Optional<Dimension> DivideDimensions(const Dimension& left, const Dimension& right) {
        return Combine(left, right, -1);
    }

    Optional<Dimension> RaiseDimension(const Dimension& dimension, double power) {
        Dimension result;
        for (size_t base = 0; base < Dimension::kBaseCount; ++base) {
            if (dimension.halves[base] == 0) {
                continue;
            }
            const double halves = dimension.halves[base] * power;
            // Written so that a NaN fails it
            if (!(std::abs(halves) <= kMaxHalves) || std::trunc(halves) != halves) {
                return std::nullopt;
            }
            result.halves[base] = static_cast<int8_t>(halves);
        }
        return result;
    }

    String DimensionText(const Dimension& dimension) {
        for (const NamedDimension& named : kNamedDimensions) {
            if (named.dimension == dimension) {
                return String{named.text};
            }
        }
        String text;
        for (const BaseSymbol& symbol : kBaseSymbols) {
            const int32_t halves = dimension.halves[symbol.base];
            if (halves > 0) {
                if (!text.empty()) {
                    text += '*';
                }
                AppendPower(text, symbol.text, halves);
            }
        }
        const bool hasNumerator = !text.empty();
        for (const BaseSymbol& symbol : kBaseSymbols) {
            const int32_t halves = dimension.halves[symbol.base];
            if (halves >= 0) {
                continue;
            }
            // With nothing to divide, the first factor keeps its sign: the grammar has no `1/s`
            if (text.empty()) {
                AppendPower(text, symbol.text, halves);
                continue;
            }
            text += hasNumerator ? '/' : '*';
            AppendPower(text, symbol.text, hasNumerator ? -halves : halves);
        }
        return text;
    }

}  // namespace BECore
