#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Programs/Blocks/FieldLanguage.h>
#include <BECore/Values/Programs/Blocks/FieldProgram.h>
#include <BECore/Values/Programs/Program.h>
#include <expected>

namespace BECore {

    struct FieldRequest {
        StringView text;
        /// The shape the formula has to give
        FieldShape result = FieldShape::Scalar;
        /**
         * The sources by which the program gives the partial derivatives of the result beside it, in this order, each in the shape of its source
         * and 0 where the result does not depend on it. Only a result that is a number has them. Read while the formula compiles, never kept.
         *
         * By a symmetric tensor `e` it is the conjugate tensor `s`, with `dw = sum over all nine of s_ij de_ij`: a diagonal component is the
         * partial, an off-diagonal one half the partial by the stored component, so of a strain energy it is the stress. By a matrix it is the
         * nine partials.
         */
        Span<const FieldSource> derivatives;
        /// The unit the formula has to give. Set, its units are checked (`Units/CLAUDE.md`, a constant of the language has none); unset, nothing is
        Optional<Dimension> dimension;
    };

    /**
     * The program of a field formula. The text is parsed by `ParseExpression`, so its syntax and ExprLimits are those of a formula of the scalar
     * language; the names, the types and what the operations mean for them are this language's (`CLAUDE.md` here).
     *
     * A refusal names what was expected and found, with the 1-based column of the part of the text it is about; 0 when it is about the formula as
     * a whole or about the language.
     */
    [[nodiscard]] std::expected<FieldProgram, ProgramError> CompileField(const FieldLanguage& language, const FieldRequest& request);

}  // namespace BECore
