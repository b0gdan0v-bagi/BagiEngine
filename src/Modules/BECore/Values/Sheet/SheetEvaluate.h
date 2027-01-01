#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Sheet/SheetData.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A bound of a computed row. A broken one is an answer, not an error
    struct SheetLimit {
        /// In the row's unit
        double bound = 0.0;
        /// The distance to the bound in the row's unit, positive on the allowed side
        double margin = 0.0;
        /// `bound / value` of a maximum, `value / bound` of a minimum: how many times over the value is inside. Only when the value and the bound are both positive
        Optional<double> factor;
        /// The value is on the allowed side or at the bound
        bool ok = true;
    };

    /// A row of a computed sheet
    struct SheetRow {
        String name;
        /// As written; empty when the row has none
        String symbol;
        String title;
        String unit;
        /// The formula's text; empty for an input
        String expr;
        /// In `unit`
        double value = 0.0;
        int32_t digits = SheetLimits::kDefaultDigits;
        Optional<SheetLimit> min;
        Optional<SheetLimit> max;
    };

    /// What is wrong with a sheet, and where
    struct SheetError {
        /// The whole message, the row named in it
        String text;
        /// The row it is about, counted over the inputs and then the formulas of the document; -1 for the sheet as a whole
        int32_t row = -1;
    };

    /**
     * @brief Computes a sheet: every row with its value and limits, the inputs and then the formulas, each in document order; or every error found and no value at all
     *
     * The rules of the names, the units and the limits are `Sheet/CLAUDE.md`. An error names its row and, inside a formula or a unit text, the column (`formula 'torque', column 14: ...`).
     * It allocates and runs when content is loaded or edited.
     */
    [[nodiscard]] std::expected<Vector<SheetRow>, Vector<SheetError>> EvaluateSheet(const SheetDocument& document);

}  // namespace BECore
