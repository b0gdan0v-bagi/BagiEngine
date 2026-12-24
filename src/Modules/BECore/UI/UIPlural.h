#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The CLDR cardinal plural categories
    CORE_ENUM(UIPluralCategory, uint8_t, Zero, One, Two, Few, Many, Other)

    /// The plural rules the engine knows, each named after a language that has it; `OtherOnly` is a language with one form for every number
    CORE_ENUM(UIPluralRule, uint8_t, OtherOnly, English, Bulgarian, Danish, Spanish, Italian, French, Russian, Belarusian, Polish, Czech, Croatian, Slovenian, Lithuanian, Latvian, Romanian, Arabic,
              Hebrew, Hindi)

    /**
     * @brief CLDR cardinal plural rules: which form of a counted word a number takes in a language ("1 point", "2 points").
     *
     * Pure: no engine service, no allocation, no interned name. The languages are those of the table in the source; any other has no rule, and a caller must not guess one.
     * A number is the text a variable holds: `[-+]?digits` with an optional `.digits`. Anything else (empty, `1e5`, `1.`, `.5`, `1,5`, a space) is `Other`. The rules look at the
     * absolute value, and at the fraction digits as they are written: `1.0` is not `1` to a rule that asks for none. Compact notation (`1M`) is not supported.
     */
    namespace UIPlural {

        /// A set of categories, the Bit() of each
        using Categories = uint8_t;

        [[nodiscard]] constexpr Categories Bit(UIPluralCategory category) {
            return static_cast<Categories>(1u << static_cast<uint32_t>(category));
        }

        /// `zero` ... `other`: the name of a form in a file
        [[nodiscard]] StringView GetName(UIPluralCategory category);

        /// The rule of a language id (`ru`, `pt-PT`, `ru_RU`), in any case and with `_` as `-`: of the whole id when the table has it, else of the part before the first `-`
        [[nodiscard]] Optional<UIPluralRule> FindRule(StringView language);

        /// Every category @p rule can give; `Other` is in all of them
        [[nodiscard]] Categories GetCategories(UIPluralRule rule);

        [[nodiscard]] UIPluralCategory Categorize(UIPluralRule rule, StringView number);

    }  // namespace UIPlural

}  // namespace BECore
