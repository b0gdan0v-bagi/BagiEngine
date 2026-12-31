#include "UnitText.h"

#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        struct UnitSymbol {
            StringView text;
            double factor = 1.0;
            Dimension dimension;
            bool takesPrefix = false;
        };

        constexpr Array<UnitSymbol, 29> kSymbols{{
            {"m", 1.0, Dimension::Of(1), true},
            {"g", 1e-3, Dimension::Of(0, 1), true},
            {"s", 1.0, Dimension::Of(0, 0, 1), true},
            {"A", 1.0, Dimension::Of(0, 0, 0, 1), true},
            {"K", 1.0, Dimension::Of(0, 0, 0, 0, 1), true},
            {"mol", 1.0, Dimension::Of(0, 0, 0, 0, 0, 1), true},
            {"cd", 1.0, Dimension::Of(0, 0, 0, 0, 0, 0, 1), true},
            {"N", 1.0, Dimension::Of(1, 1, -2), true},
            {"Pa", 1.0, Dimension::Of(-1, 1, -2), true},
            {"J", 1.0, Dimension::Of(2, 1, -2), true},
            {"W", 1.0, Dimension::Of(2, 1, -3), true},
            {"Hz", 1.0, Dimension::Of(0, 0, -1), true},
            {"C", 1.0, Dimension::Of(0, 0, 1, 1), true},
            {"V", 1.0, Dimension::Of(2, 1, -3, -1), true},
            {"Ohm", 1.0, Dimension::Of(2, 1, -3, -2), true},
            {"F", 1.0, Dimension::Of(-2, -1, 4, 2), true},
            {"H", 1.0, Dimension::Of(2, 1, -2, -2), true},
            {"T", 1.0, Dimension::Of(0, 1, -2, -1), true},
            {"S", 1.0, Dimension::Of(-2, -1, 3, 2), true},
            {"Wb", 1.0, Dimension::Of(2, 1, -2, -1), true},
            {"L", 1e-3, Dimension::Of(3), true},
            {"bar", 1e5, Dimension::Of(-1, 1, -2), true},
            {"rad", 1.0, {}, true},
            {"t", 1e3, Dimension::Of(0, 1), false},
            {"min", 60.0, Dimension::Of(0, 0, 1), false},
            {"h", 3600.0, Dimension::Of(0, 0, 1), false},
            {"deg", std::numbers::pi / 180.0, {}, false},
            {"rev", 2.0 * std::numbers::pi, {}, false},
            {"%", 0.01, {}, false},
        }};

        struct UnitPrefix {
            char letter = 0;
            double factor = 1.0;
        };

        constexpr Array<UnitPrefix, 11> kPrefixes{{{'p', 1e-12}, {'n', 1e-9}, {'u', 1e-6}, {'m', 1e-3}, {'c', 1e-2}, {'d', 1e-1}, {'h', 1e2}, {'k', 1e3}, {'M', 1e6}, {'G', 1e9}, {'T', 1e12}}};

        const UnitSymbol* FindExact(StringView text) {
            for (const UnitSymbol& symbol : kSymbols) {
                if (symbol.text == text) {
                    return &symbol;
                }
            }
            return nullptr;
        }

        /// The whole symbol first, so that `min`, `mol`, `T` and `h` are never read as a prefix and a rest
        Optional<UnitFactor> FindUnit(StringView text) {
            if (const UnitSymbol* exact = FindExact(text)) {
                return UnitFactor{0, exact->text, Unit{exact->dimension, exact->factor}};
            }
            if (text.size() < 2) {
                return std::nullopt;
            }
            const UnitSymbol* rest = FindExact(text.substr(1));
            if (rest == nullptr || !rest->takesPrefix) {
                return std::nullopt;
            }
            for (const UnitPrefix& prefix : kPrefixes) {
                if (prefix.letter == text.front()) {
                    return UnitFactor{prefix.letter, rest->text, Unit{rest->dimension, prefix.factor * rest->factor}};
                }
            }
            return std::nullopt;
        }

        bool IsSymbolByte(char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '%';
        }

        bool IsExponentByte(char c) {
            return (c >= '0' && c <= '9') || c == '.' || c == '-';
        }

        std::unexpected<ProgramError> Fail(size_t offset, String message) {
            return std::unexpected(ProgramError{std::move(message), static_cast<uint32_t>(offset + 1)});
        }

    }  // namespace

    std::expected<UnitFactors, ProgramError> SplitUnit(StringView text) {
        if (text.size() > UnitLimits::kMaxTextBytes) {
            return Fail(UnitLimits::kMaxTextBytes, Format("a unit is at most {} characters long", UnitLimits::kMaxTextBytes));
        }
        UnitFactors result;
        if (text.empty()) {
            return result;
        }
        size_t at = 0;
        bool divides = false;
        while (true) {
            const size_t start = at;
            while (at < text.size() && IsSymbolByte(text[at])) {
                ++at;
            }
            if (at == start) {
                return Fail(start, "expected a unit symbol (symbols are joined by '*' and '/', with no spaces and no parentheses)");
            }
            const StringView symbol = text.substr(start, at - start);
            Optional<UnitFactor> factor = FindUnit(symbol);
            if (!factor) {
                if (symbol == "degC" || symbol == "degF") {
                    return Fail(start, Format("'{}' has an offset zero, which a factor cannot express: use K", symbol));
                }
                return Fail(start, Format("unknown unit '{}'", symbol));
            }
            factor->divides = divides;
            factor->column = static_cast<uint32_t>(start + 1);

            if (at < text.size() && text[at] == '^') {
                const size_t number = ++at;
                while (at < text.size() && IsExponentByte(text[at])) {
                    ++at;
                }
                const Optional<double> parsed = StringUtils::ParseNumber<double>(text.substr(number, at - number));
                if (!parsed || std::trunc(*parsed * 2.0) != *parsed * 2.0 || std::abs(*parsed) > Dimension::kMaxExponent) {
                    return Fail(number, Format("'^' takes a whole or half number from -{0} to {0}", Dimension::kMaxExponent));
                }
                factor->exponent = *parsed;
            }
            result.push_back(*factor);

            if (at == text.size()) {
                return result;
            }
            if (text[at] != '*' && text[at] != '/') {
                return Fail(at, "expected '*' or '/' between units");
            }
            divides = text[at] == '/';
            ++at;
        }
    }

    std::expected<Unit, ProgramError> ParseUnit(StringView text) {
        const std::expected<UnitFactors, ProgramError> factors = SplitUnit(text);
        if (!factors.has_value()) {
            return std::unexpected(factors.error());
        }
        Unit result;
        for (const UnitFactor& factor : *factors) {
            const double exponent = factor.divides ? -factor.exponent : factor.exponent;
            const Optional<Dimension> raised = RaiseDimension(factor.unit.dimension, exponent);
            const Optional<Dimension> combined = raised ? MultiplyDimensions(result.dimension, *raised) : std::nullopt;
            result.factor *= std::pow(factor.unit.factor, exponent);
            if (!combined || !std::isnormal(result.factor)) {
                return Fail(factor.column - 1, "the powers of this unit are out of range");
            }
            result.dimension = *combined;
        }
        return result;
    }

}  // namespace BECore
