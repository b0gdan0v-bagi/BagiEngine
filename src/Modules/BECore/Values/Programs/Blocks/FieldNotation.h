#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Values/Notation/Notation.h>
#include <BECore/Values/Programs/Blocks/FieldLanguage.h>

namespace BECore {

    /**
     * @brief The typeset form of a field formula; nullopt for a text that does not parse or holds what cannot be set (`BuildFieldNotation`)
     *
     * It checks no type: the formula is compiled as well. @p symbol gives the fragment a name of a variable or a constant is shown as, and
     * @p operatorNotation that of an operator's call, or nullopt for the call set as a function, `grad(m)`.
     */
    [[nodiscard]] Optional<NotationNode> NotateFieldFormula(const FieldLanguage& language, StringView text, FunctionRef<NotationNode(StringView)> symbol,
                                                            FunctionRef<Optional<NotationNode>(StringView name, StringView argument)> operatorNotation);

    /// The same with every name as its own symbol (`NameSymbol`) and every operator as a function
    [[nodiscard]] Optional<NotationNode> NotateFieldFormula(const FieldLanguage& language, StringView text);

}  // namespace BECore
