#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Notation/Notation.h>

namespace BECore {

    /// The LaTeX of a tree, for math mode; it needs `amsmath`
    [[nodiscard]] String WriteLatex(const NotationNode& node);

}  // namespace BECore
