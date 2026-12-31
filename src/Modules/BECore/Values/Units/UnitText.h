#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Programs/Program.h>
#include <BECore/Values/Units/Dimension.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    namespace UnitLimits {
        inline constexpr size_t kMaxTextBytes = 64;
    }  // namespace UnitLimits

    struct Unit {
        Dimension dimension;
        /// A number in the unit times this is the number in SI
        double factor = 1.0;
    };

    /// One symbol of a unit text, as written
    struct UnitFactor {
        /// The prefix letter; 0 for none
        char prefix = 0;
        /// The symbol without its prefix; it outlives the text
        StringView symbol;
        /// One of the prefixed symbol, to the first power
        Unit unit;
        /// The power written after '^'
        double exponent = 1.0;
        /// It stands after a '/', so it divides
        bool divides = false;
        /// The 1-based byte it starts at
        uint32_t column = 0;
    };

    using UnitFactors = SmallVector<UnitFactor, 4>;

    /// The symbols of a unit text in the order written, none for an empty text; the grammar is that of `ParseUnit`, which also checks that the powers combine within range
    [[nodiscard]] std::expected<UnitFactors, ProgramError> SplitUnit(StringView text);

    /**
     * @brief The unit a text such as `MPa*m^0.5` or `N/mm^2` names, or what is wrong with it and at which byte (1-based)
     *
     * The grammar and the symbols are `Units/CLAUDE.md`. An empty text is no unit, factor 1.
     */
    [[nodiscard]] std::expected<Unit, ProgramError> ParseUnit(StringView text);

}  // namespace BECore
