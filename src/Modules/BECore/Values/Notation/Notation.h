#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Values/Programs/ExprAst.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(NotationKind, uint8_t, Number, Symbol, Word, Sign, Row, Fraction, Power, Root, Fence, Function, Quantity)
    CORE_ENUM(NotationSign, uint8_t, Plus, Minus, Dot, Slash, Negate, Not, And, Or, Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual)
    CORE_ENUM(NotationFence, uint8_t, Parentheses, Bars, Floor, Ceiling)

    /**
     * @brief A node of a typeset formula
     *
     * The tree says everything a view shows, parentheses included (a `Fence`), so two views of it cannot disagree (`Notation/CLAUDE.md`). Its texts are UTF-8 as a reader sees
     * them: a Greek letter is the letter, not its name.
     */
    struct NotationNode {
        NotationKind kind = NotationKind::Row;
        /// `Sign`
        NotationSign sign = NotationSign::Plus;
        /// `Fence`
        NotationFence fence = NotationFence::Parentheses;
        /// `Number`: the digits, with a leading `-` when negative; `Symbol`: the base; `Word` (set upright: a unit, a literal) and `Function`: the name
        String text;
        /// `Symbol` and `Function`; the parts of a `Symbol`'s are joined by ','
        String subscript;
        /// `Row`: operands and signs in order; `Fraction`: numerator, denominator; `Power`: base, exponent; `Root`, `Fence`: the content; `Function`: the arguments; `Quantity`: number, unit
        Vector<NotationNode> children;
    };

    /// A number from its text (`-3`, `10.5`); one with an exponent (`1.2e-06`) becomes a product with a power of ten
    [[nodiscard]] NotationNode MakeNumber(StringView text);

    [[nodiscard]] NotationNode MakeSign(NotationSign sign);

    [[nodiscard]] NotationNode MakeRow(Vector<NotationNode> children);

    /// Whether the unit tree @p unit begins with the degree sign, which stands against its number
    [[nodiscard]] bool StartsWithDegree(const NotationNode& unit);

    /// A unit from its text (`Units/CLAUDE.md`), an empty row for no unit; nullopt for a text `SplitUnit` refuses
    [[nodiscard]] Optional<NotationNode> MakeUnit(StringView text);

    /// A number with its unit, the plain number for an empty @p unit; nullopt as `MakeUnit`
    [[nodiscard]] Optional<NotationNode> MakeQuantity(StringView number, StringView unit);

    /**
     * @brief The notation of a formula; nullopt for a tree it cannot set (a member, an index, a text, a call of no function of the language)
     *
     * @p name gives the fragment a name is shown as (a symbol, or a quantity when numbers are put in); `pi` is not asked for. Whatever it returns gets the parentheses its place
     * needs.
     */
    [[nodiscard]] Optional<NotationNode> BuildNotation(const ExprAst& ast, FunctionRef<NotationNode(StringView)> name);

}  // namespace BECore
