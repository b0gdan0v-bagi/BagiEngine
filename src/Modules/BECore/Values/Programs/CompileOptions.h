#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/ValueTables.h>

namespace BECore {

    class NamedFormulas;

    /// A name a formula reads as a `double` that is known while it compiles
    struct CompileConstant {
        StringView name;
        double value = 0.0;
    };

    /// What a caller of `CompileExpression` / `CompileValue` may change about one compile
    struct CompileOptions {
        /// The provider of `ByLevel('Name', i)`: read while the formula compiles, never kept. Null: a formula that names a table is a load error
        const IValueTables* tables = nullptr;
        /// Whether the peephole pass fuses instructions of the built code; the fused program computes what the unfused one does, bit for bit. Off for tests and benchmarks
        bool fuse = true;
        /// The formulas the text may read by name (`Formulas/NamedFormulas.h`): read while the formula compiles, never kept. Null: there are none
        const NamedFormulas* formulas = nullptr;
        /// Names the text and every named formula it reads see as constants, ahead of the named formulas, the levels and the enumerators: folded into the code, read while it compiles
        /// and never kept. Their number is not limited and they hold no register
        Span<const CompileConstant> constants;
    };

}  // namespace BECore
