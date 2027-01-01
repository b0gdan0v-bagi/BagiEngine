#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Values/Programs/ExprAst.h>
#include <BECore/Values/Programs/Program.h>
#include <BECore/Values/Units/Dimension.h>
#include <expected>

namespace BECore {

    /**
     * @brief The dimension of what a formula computes, or the first node whose units disagree and its column
     *
     * The rules are `Units/CLAUDE.md`. It says nothing about types: the formula is compiled as well, and `lookup` answers for the names (nullopt: unknown). A construct with no rule
     * here is refused, never passed through.
     */
    [[nodiscard]] std::expected<Dimension, ProgramError> CheckDimensions(const ExprAst& ast, FunctionRef<Optional<Dimension>(StringView)> lookup);

}  // namespace BECore
