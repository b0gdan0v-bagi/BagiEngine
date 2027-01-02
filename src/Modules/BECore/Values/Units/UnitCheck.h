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

    /**
     * @brief Where the units of a field formula (`Programs/Blocks/`) disagree among themselves or with @p expected; nullopt when nowhere
     *
     * The rules are those of `CheckDimensions` and the field ones of `Units/CLAUDE.md`. `lookup` answers for the variables and constants, a component
     * being asked by its variable's name, and `operators` for the call `name(argument)` of an operator of the host's, the argument empty for `name()`.
     * A disagreement with @p expected is of the formula as a whole, column 0; a formula of written zeros alone agrees with any.
     */
    [[nodiscard]] Optional<ProgramError> CheckFieldDimensions(const ExprAst& ast, const Dimension& expected, FunctionRef<Optional<Dimension>(StringView)> lookup,
                                                              FunctionRef<Optional<Dimension>(StringView name, StringView argument)> operators);

}  // namespace BECore
