#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The place of a node in its graph. The operands of a node are always earlier nodes
    using BlockNodeId = uint32_t;

    /// An operation on `double`; a boolean is 0 or 1. Select takes the condition first, Lerp the weight last, Atan2 y and then x
    CORE_ENUM(BlockOp, uint8_t, Input, Const, Neg, Not, Add, Sub, Mul, Div, Eq, Ne, Lt, Le, Gt, Ge, And, Or, Select, Min, Max, Abs, Floor, Ceil, Round, Sqrt, Pow, Exp, Log, Log10, Sin, Cos, Tan, Asin,
              Acos, Atan, Atan2, Lerp)

    inline constexpr size_t kMaxBlockOperands = 3;

    /// How many operands @p op reads: none for Input and Const
    [[nodiscard]] size_t BlockOpArity(BlockOp op);

    /**
     * Writes `target[i]`, for each of @p count cells, from `first[i]`, `second[i]` and `third[i]`, of which BlockOpArity(op) are read. The one
     * definition of an operation: a program runs it and the graph folds with it, so a folded value has the bits of a run one. @p target may be
     * one of the operands, but the compiled loop then runs one cell at a time. Input and Const are no operation.
     */
    void RunBlockOp(BlockOp op, double* target, const double* first, const double* second, const double* third, size_t count);

    struct BlockNode {
        BlockOp op = BlockOp::Const;
        /// The first BlockOpArity(op) are operands, the others 0
        Array<BlockNodeId, kMaxBlockOperands> operands{};
        /// Input: the index the graph's user knows it by
        uint32_t input = 0;
        /// Const
        double value = 0.0;

        /// Of the bits of value: -0 is another node than 0, and a NaN equals itself
        [[nodiscard]] bool operator==(const BlockNode& other) const;
    };

    struct BlockNodeHash {
        [[nodiscard]] size_t operator()(const BlockNode& node) const;
    };

    /**
     * A hash-consed graph of operations on `double`, built from its inputs and constants up. Equal nodes are one node; the operands of Add and Mul
     * are ordered by id, which changes no bit of an IEEE result.
     *
     * Building folds an operation on constants, gives @p x for `x + 0`, `0 + x`, `x - 0`, `x * 1`, `1 * x` and `x / 1`, gives 0 for `x * 0`,
     * `0 * x` and `0 / x`, and takes the branch of a `select` whose condition is a constant or whose branches are one node. A literal 0 therefore
     * hides a NaN or an infinity of the other operand, and the sign of a zero result is not kept. No other algebra is done.
     *
     * A formula never asserts: one that needs more than kMaxNodes nodes sets Overflowed(), and from then on a node that is not there yet comes back
     * as an earlier one, so the graph stays usable and what it computes means nothing.
     */
    class BlockGraph {
    public:
        static constexpr size_t kMaxNodes = 65536;

        [[nodiscard]] BlockNodeId Input(uint32_t index);
        [[nodiscard]] BlockNodeId Const(double value);

        /// The node of @p op over earlier nodes, as many as BlockOpArity(op)
        [[nodiscard]] BlockNodeId Apply(BlockOp op, BlockNodeId a);
        [[nodiscard]] BlockNodeId Apply(BlockOp op, BlockNodeId a, BlockNodeId b);
        [[nodiscard]] BlockNodeId Apply(BlockOp op, BlockNodeId a, BlockNodeId b, BlockNodeId c);

        /**
         * The node of the partial derivative of @p node by `Input(input)`, the other inputs held, built in this graph. Forward mode: the derivative
         * of `select(c, a, b)` is `select(c, a', b')`, so the branch not taken brings neither a NaN nor an infinity. A part that does not depend on
         * the input has the derivative 0, whatever it is multiplied by. Where an operation is not smooth it is the derivative of the side the
         * operation takes; floor, ceil, round, comparisons and logic give 0.
         */
        [[nodiscard]] BlockNodeId Derivative(BlockNodeId node, uint32_t input);

        [[nodiscard]] bool Overflowed() const {
            return _overflowed;
        }

        /// Valid until the next node is built
        [[nodiscard]] const BlockNode& operator[](BlockNodeId node) const;

        [[nodiscard]] size_t Size() const {
            return _nodes.size();
        }

        /// A flag per node of the graph: set on the @p roots and on every node they are computed from
        [[nodiscard]] Vector<uint8_t> Reachable(Span<const BlockNodeId> roots) const;

    private:
        using Operands = Array<BlockNodeId, kMaxBlockOperands>;

        [[nodiscard]] bool IsConst(BlockNodeId node) const;
        /// Whether @p node is a constant equal to @p value, either zero counting as 0
        [[nodiscard]] bool IsConst(BlockNodeId node, double value) const;
        [[nodiscard]] BlockNodeId Build(BlockOp op, const Operands& operands);
        /// The node that stands for @p op over @p operands without being built, when there is one
        [[nodiscard]] Optional<BlockNodeId> Simplify(BlockOp op, const Operands& operands);
        [[nodiscard]] BlockNodeId Intern(const BlockNode& node);

        /// The derivative of an operation from @p derivatives, those of the nodes before it
        [[nodiscard]] BlockNodeId DerivativeOf(BlockNodeId node, const Vector<BlockNodeId>& derivatives);
        /// `derivative * factor`, and 0 for a derivative of 0 even where the product would be NaN
        [[nodiscard]] BlockNodeId Term(BlockNodeId derivative, BlockNodeId factor);
        /// `numerator / denominator`, and 0 for a numerator of 0 even where the quotient would be NaN
        [[nodiscard]] BlockNodeId Over(BlockNodeId numerator, BlockNodeId denominator);

        Vector<BlockNode> _nodes;
        HashMap<BlockNode, BlockNodeId, BlockNodeHash> _ids;
        bool _overflowed = false;
    };

}  // namespace BECore
