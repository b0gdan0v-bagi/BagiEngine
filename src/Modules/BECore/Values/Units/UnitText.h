#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Programs/Program.h>
#include <BECore/Values/Units/Dimension.h>
#include <cstddef>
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

    /**
     * @brief The unit a text such as `MPa*m^0.5` or `N/mm^2` names, or what is wrong with it and at which byte (1-based)
     *
     * The grammar and the symbols are `Units/CLAUDE.md`. An empty text is no unit, factor 1.
     */
    [[nodiscard]] std::expected<Unit, ProgramError> ParseUnit(StringView text);

}  // namespace BECore
