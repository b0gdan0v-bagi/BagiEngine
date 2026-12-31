#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The document element that makes a config a sheet
    inline constexpr StringView kSheetElement = "Sheet";

    namespace SheetLimits {
        /// Inputs and formulas together: hostile content cannot grow the lookups of a compile or the chain of rows a formula reads
        inline constexpr size_t kMaxRows = 256;
        inline constexpr int32_t kDefaultDigits = 4;
        /// What a `double` can hold
        inline constexpr int32_t kMaxDigits = 17;
    }  // namespace SheetLimits

    /// A named number of a sheet as written
    struct SheetInput {
        BE_CLASS(SheetInput)

        BE_REFLECT_FIELD String name;
        /// How an equation writes the name (`Notation/CLAUDE.md`, "Symbols"); empty derives it from the name
        BE_REFLECT_FIELD String symbol;
        /// In `unit`
        BE_REFLECT_FIELD double value = 0.0;
        /// The unit text (`Units/CLAUDE.md`); empty for no unit
        BE_REFLECT_FIELD String unit;
        BE_REFLECT_FIELD String title;
        /// A bound: a number in `unit`, or a formula over the sheet with the dimension of the row; empty for none
        BE_REFLECT_FIELD String min;
        BE_REFLECT_FIELD String max;
        /// The significant digits a text shows
        BE_REFLECT_FIELD int32_t digits = SheetLimits::kDefaultDigits;
    };

    /// A named formula of a sheet as written; `unit` is what its value is read in and must have the dimension the formula gives
    struct SheetFormula {
        BE_CLASS(SheetFormula)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String symbol;
        BE_REFLECT_FIELD String expr;
        BE_REFLECT_FIELD String unit;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String min;
        BE_REFLECT_FIELD String max;
        BE_REFLECT_FIELD int32_t digits = SheetLimits::kDefaultDigits;
    };

    /// A calculation sheet as written; `EvaluateSheet` checks and computes it
    struct SheetDocument {
        BE_CLASS(SheetDocument)

        BE_REFLECT_FIELD Vector<SheetInput> inputs;
        BE_REFLECT_FIELD Vector<SheetFormula> formulas;
    };

}  // namespace BECore
