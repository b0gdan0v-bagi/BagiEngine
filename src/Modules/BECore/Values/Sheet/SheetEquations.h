#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Notation/Notation.h>
#include <BECore/Values/Sheet/SheetData.h>
#include <BECore/Values/Sheet/SheetEvaluate.h>

namespace BECore {

    /// A limit of a computed row, as a view writes it
    struct SheetLimitEquation {
        /// The row's symbol, the relation that holds and the bound: `M ≤ 11 N·m`, `>` for a broken maximum and `<` for a broken minimum
        NotationNode relation;
        NotationNode margin;
        Optional<NotationNode> factor;
        bool ok = true;
    };

    /// The notation of one row of a sheet
    struct SheetEquation {
        NotationNode symbol;
        /// `symbol = formula`; nullopt for an input and for a formula the notation cannot set, which a view shows as its text
        Optional<NotationNode> equation;
        /// The formula with the value of each row it reads put in; nullopt as `equation`, and without values
        Optional<NotationNode> numbers;
        /// The value with its unit; nullopt without values
        Optional<NotationNode> value;
        Optional<SheetLimitEquation> min;
        Optional<SheetLimitEquation> max;
    };

    /**
     * @brief The notation of every row of @p document, the inputs and then the formulas
     *
     * @p rows are those `EvaluateSheet` computed from the same document, or empty for a sheet with errors: the rows then have their symbols and equations only.
     */
    [[nodiscard]] Vector<SheetEquation> BuildSheetEquations(const SheetDocument& document, Span<const SheetRow> rows);

}  // namespace BECore
