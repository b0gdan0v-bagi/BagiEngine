#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Sheet/SheetLibrary.h>

namespace BECore {

    /// A computed sheet (one without errors) as a whole LaTeX document: its inputs, each formula with the numbers put in and its value, and the limits
    [[nodiscard]] String SheetToLatex(const LoadedSheet& sheet);

}  // namespace BECore
