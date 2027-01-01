#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Notation/Notation.h>
#include <cstddef>
#include <expected>

namespace BECore {

    namespace SymbolLimits {
        inline constexpr size_t kMaxTextBytes = 48;
    }  // namespace SymbolLimits

    /// A Greek letter a symbol may be written with: by its name in a text, as itself in a tree, as its command in LaTeX
    struct GreekLetter {
        StringView name;
        StringView letter;
        StringView latex;
    };

    /// The letter @p text names or is (the micro sign is `mu`); null when it is neither
    [[nodiscard]] const GreekLetter* FindGreekLetter(StringView text);

    /**
     * @brief The symbol a text such as `F`, `sigma_max` or `d_1,2` writes, or why it is none
     *
     * The syntax is `Notation/CLAUDE.md`. It is the only way a text of a file becomes a symbol, so it takes nothing a view could read as a command.
     */
    [[nodiscard]] std::expected<NotationNode, String> ParseSymbol(StringView text);

    /// The symbol of a name of a formula that has none of its own: the name split at '_', the first part the base and the others the subscript
    [[nodiscard]] NotationNode NameSymbol(StringView name);

}  // namespace BECore
