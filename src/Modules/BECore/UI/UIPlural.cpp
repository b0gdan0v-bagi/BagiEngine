#include "UIPlural.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore::UIPlural {

    namespace {

        struct LanguageRule {
            StringView language;  ///< lower case, with `-`
            UIPluralRule rule;
        };

        constexpr LanguageRule kLanguageRules[] = {
            {"ja", UIPluralRule::OtherOnly}, {"zh", UIPluralRule::OtherOnly}, {"ko", UIPluralRule::OtherOnly},  {"vi", UIPluralRule::OtherOnly}, {"th", UIPluralRule::OtherOnly},
            {"id", UIPluralRule::OtherOnly}, {"ms", UIPluralRule::OtherOnly}, {"en", UIPluralRule::English},    {"de", UIPluralRule::English},   {"nl", UIPluralRule::English},
            {"sv", UIPluralRule::English},   {"fi", UIPluralRule::English},   {"et", UIPluralRule::English},    {"bg", UIPluralRule::Bulgarian}, {"el", UIPluralRule::Bulgarian},
            {"hu", UIPluralRule::Bulgarian}, {"tr", UIPluralRule::Bulgarian}, {"no", UIPluralRule::Bulgarian},  {"nb", UIPluralRule::Bulgarian}, {"nn", UIPluralRule::Bulgarian},
            {"da", UIPluralRule::Danish},    {"es", UIPluralRule::Spanish},   {"it", UIPluralRule::Italian},    {"ca", UIPluralRule::Italian},   {"pt-pt", UIPluralRule::Italian},
            {"fr", UIPluralRule::French},    {"pt", UIPluralRule::French},    {"ru", UIPluralRule::Russian},    {"uk", UIPluralRule::Russian},   {"be", UIPluralRule::Belarusian},
            {"pl", UIPluralRule::Polish},    {"cs", UIPluralRule::Czech},     {"sk", UIPluralRule::Czech},      {"hr", UIPluralRule::Croatian},  {"sr", UIPluralRule::Croatian},
            {"bs", UIPluralRule::Croatian},  {"sl", UIPluralRule::Slovenian}, {"lt", UIPluralRule::Lithuanian}, {"lv", UIPluralRule::Latvian},   {"ro", UIPluralRule::Romanian},
            {"ar", UIPluralRule::Arabic},    {"he", UIPluralRule::Hebrew},    {"hi", UIPluralRule::Hindi},      {"fa", UIPluralRule::Hindi},
        };

        /// The integer part is kept modulo this, the largest number a rule compares it with
        constexpr uint32_t kMillion = 1000000;

        /// The CLDR operands of a number, cut to what the rules ask, so that a number of any length fits
        struct Operands {
            uint32_t integer = 0;       ///< `i`, modulo kMillion
            bool large = false;         ///< `i` is kMillion or more
            size_t fractionDigits = 0;  ///< `v`
            uint32_t fraction = 0;      ///< the last two digits of `f`
            bool whole = true;          ///< `t = 0`

            /// `i = value`
            [[nodiscard]] bool IntegerIs(uint32_t value) const {
                return !large && integer == value;
            }

            /// `n = value`: a number with a fraction equals no integer
            [[nodiscard]] bool NumberIs(uint32_t value) const {
                return whole && IntegerIs(value);
            }

            /// `i != 0 and i % 1000000 = 0 and v = 0`
            [[nodiscard]] bool IsMillions() const {
                return large && integer == 0 && fractionDigits == 0;
            }
        };

        Optional<Operands> ParseOperands(StringView number) {
            size_t at = !number.empty() && (number[0] == '-' || number[0] == '+') ? 1 : 0;
            Operands operands;
            const size_t integerStart = at;
            for (; at < number.size() && AsciiText::IsDigit(number[at]); ++at) {
                const uint32_t next = operands.integer * 10 + static_cast<uint32_t>(number[at] - '0');
                operands.large = operands.large || next >= kMillion;
                operands.integer = next % kMillion;
            }
            if (at == integerStart) {
                return std::nullopt;
            }
            if (at < number.size() && number[at] == '.') {
                const size_t fractionStart = ++at;
                for (; at < number.size() && AsciiText::IsDigit(number[at]); ++at) {
                    const uint32_t digit = static_cast<uint32_t>(number[at] - '0');
                    operands.fraction = (operands.fraction * 10 + digit) % 100;
                    operands.whole = operands.whole && digit == 0;
                }
                operands.fractionDigits = at - fractionStart;
                if (operands.fractionDigits == 0) {
                    return std::nullopt;
                }
            }
            if (at != number.size()) {
                return std::nullopt;
            }
            return operands;
        }

        constexpr bool InRange(uint32_t value, uint32_t first, uint32_t last) {
            return value >= first && value <= last;
        }

        /// `x % 10 = 1 and x % 100 != 11`
        constexpr bool EndsWithOne(uint32_t value) {
            return value % 10 == 1 && value % 100 != 11;
        }

        /// `x % 10 = 2..4 and x % 100 != 12..14`
        constexpr bool EndsWithFew(uint32_t value) {
            return InRange(value % 10, 2, 4) && !InRange(value % 100, 12, 14);
        }

        UIPluralCategory Apply(UIPluralRule rule, const Operands& operands) {
            using enum UIPluralCategory;

            const uint32_t i = operands.integer;
            const uint32_t i10 = i % 10;
            const uint32_t i100 = i % 100;
            const uint32_t f = operands.fraction;
            const size_t v = operands.fractionDigits;

            switch (rule) {
                case UIPluralRule::OtherOnly:
                    return Other;
                case UIPluralRule::English:
                    return v == 0 && operands.IntegerIs(1) ? One : Other;
                case UIPluralRule::Bulgarian:
                    return operands.NumberIs(1) ? One : Other;
                case UIPluralRule::Danish:
                    return operands.NumberIs(1) || (!operands.whole && (operands.IntegerIs(0) || operands.IntegerIs(1))) ? One : Other;
                case UIPluralRule::Spanish:
                    if (operands.NumberIs(1)) {
                        return One;
                    }
                    return operands.IsMillions() ? Many : Other;
                case UIPluralRule::Italian:
                    if (v == 0 && operands.IntegerIs(1)) {
                        return One;
                    }
                    return operands.IsMillions() ? Many : Other;
                case UIPluralRule::French:
                    if (operands.IntegerIs(0) || operands.IntegerIs(1)) {
                        return One;
                    }
                    return operands.IsMillions() ? Many : Other;
                case UIPluralRule::Russian:
                    if (v != 0) {
                        return Other;
                    }
                    if (EndsWithOne(i)) {
                        return One;
                    }
                    if (EndsWithFew(i)) {
                        return Few;
                    }
                    return i10 == 0 || InRange(i10, 5, 9) || InRange(i100, 11, 14) ? Many : Other;
                case UIPluralRule::Belarusian:
                    if (!operands.whole) {
                        return Other;
                    }
                    if (EndsWithOne(i)) {
                        return One;
                    }
                    if (EndsWithFew(i)) {
                        return Few;
                    }
                    return i10 == 0 || InRange(i10, 5, 9) || InRange(i100, 11, 14) ? Many : Other;
                case UIPluralRule::Polish:
                    if (v != 0) {
                        return Other;
                    }
                    if (operands.IntegerIs(1)) {
                        return One;
                    }
                    if (EndsWithFew(i)) {
                        return Few;
                    }
                    return i10 <= 1 || InRange(i10, 5, 9) || InRange(i100, 12, 14) ? Many : Other;
                case UIPluralRule::Czech:
                    if (v != 0) {
                        return Many;
                    }
                    if (operands.IntegerIs(1)) {
                        return One;
                    }
                    return !operands.large && InRange(i, 2, 4) ? Few : Other;
                case UIPluralRule::Croatian:
                    // Without fraction digits `f` is 0, so its terms hold for none
                    if ((v == 0 && EndsWithOne(i)) || EndsWithOne(f)) {
                        return One;
                    }
                    return (v == 0 && EndsWithFew(i)) || EndsWithFew(f) ? Few : Other;
                case UIPluralRule::Slovenian:
                    if (v != 0 || InRange(i100, 3, 4)) {
                        return Few;
                    }
                    if (i100 == 1) {
                        return One;
                    }
                    return i100 == 2 ? Two : Other;
                case UIPluralRule::Lithuanian:
                    if (!operands.whole) {
                        return Many;
                    }
                    if (InRange(i100, 11, 19)) {
                        return Other;
                    }
                    if (i10 == 1) {
                        return One;
                    }
                    return InRange(i10, 2, 9) ? Few : Other;
                case UIPluralRule::Latvian:
                    if ((operands.whole && (i10 == 0 || InRange(i100, 11, 19))) || (v == 2 && InRange(f, 11, 19))) {
                        return Zero;
                    }
                    return (operands.whole && EndsWithOne(i)) || (v == 2 && EndsWithOne(f)) || (v != 2 && f % 10 == 1) ? One : Other;
                case UIPluralRule::Romanian:
                    if (v == 0 && operands.IntegerIs(1)) {
                        return One;
                    }
                    // `n != 1` holds here: the integer 1 was answered above
                    return v != 0 || operands.NumberIs(0) || InRange(i100, 1, 19) ? Few : Other;
                case UIPluralRule::Arabic:
                    if (!operands.whole) {
                        return Other;
                    }
                    if (operands.IntegerIs(0)) {
                        return Zero;
                    }
                    if (operands.IntegerIs(1)) {
                        return One;
                    }
                    if (operands.IntegerIs(2)) {
                        return Two;
                    }
                    if (InRange(i100, 3, 10)) {
                        return Few;
                    }
                    return InRange(i100, 11, 99) ? Many : Other;
                case UIPluralRule::Hebrew:
                    if ((v == 0 && operands.IntegerIs(1)) || (v != 0 && operands.IntegerIs(0))) {
                        return One;
                    }
                    return v == 0 && operands.IntegerIs(2) ? Two : Other;
                case UIPluralRule::Hindi:
                    return operands.IntegerIs(0) || operands.NumberIs(1) ? One : Other;
            }
            return Other;
        }

        Optional<UIPluralRule> FindTag(StringView tag) {
            for (const LanguageRule& entry : kLanguageRules) {
                if (entry.language.size() != tag.size()) {
                    continue;
                }
                size_t at = 0;
                while (at < tag.size() && entry.language[at] == (tag[at] == '_' ? '-' : AsciiText::ToLower(tag[at]))) {
                    ++at;
                }
                if (at == tag.size()) {
                    return entry.rule;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    StringView GetName(UIPluralCategory category) {
        switch (category) {
            case UIPluralCategory::Zero:
                return "zero";
            case UIPluralCategory::One:
                return "one";
            case UIPluralCategory::Two:
                return "two";
            case UIPluralCategory::Few:
                return "few";
            case UIPluralCategory::Many:
                return "many";
            case UIPluralCategory::Other:
                return "other";
        }
        return {};
    }

    Optional<UIPluralRule> FindRule(StringView language) {
        if (const auto rule = FindTag(language)) {
            return rule;
        }
        const size_t dash = language.find_first_of("-_");
        return dash == StringView::npos ? std::nullopt : FindTag(language.substr(0, dash));
    }

    Categories GetCategories(UIPluralRule rule) {
        using enum UIPluralCategory;

        const Categories oneOther = Bit(One) | Bit(Other);
        switch (rule) {
            case UIPluralRule::OtherOnly:
                return Bit(Other);
            case UIPluralRule::English:
            case UIPluralRule::Bulgarian:
            case UIPluralRule::Danish:
            case UIPluralRule::Hindi:
                return oneOther;
            case UIPluralRule::Spanish:
            case UIPluralRule::Italian:
            case UIPluralRule::French:
                return oneOther | Bit(Many);
            case UIPluralRule::Russian:
            case UIPluralRule::Belarusian:
            case UIPluralRule::Polish:
            case UIPluralRule::Czech:
            case UIPluralRule::Lithuanian:
                return oneOther | Bit(Few) | Bit(Many);
            case UIPluralRule::Croatian:
            case UIPluralRule::Romanian:
                return oneOther | Bit(Few);
            case UIPluralRule::Slovenian:
                return oneOther | Bit(Two) | Bit(Few);
            case UIPluralRule::Latvian:
                return oneOther | Bit(Zero);
            case UIPluralRule::Arabic:
                return oneOther | Bit(Zero) | Bit(Two) | Bit(Few) | Bit(Many);
            case UIPluralRule::Hebrew:
                return oneOther | Bit(Two);
        }
        return Bit(Other);
    }

    UIPluralCategory Categorize(UIPluralRule rule, StringView number) {
        const Optional<Operands> operands = ParseOperands(number);
        return operands ? Apply(rule, *operands) : UIPluralCategory::Other;
    }

}  // namespace BECore::UIPlural
