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
     * one of the operands. Input and Const are no operation.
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
     */
    class BlockGraph {
    public:
        [[nodiscard]] BlockNodeId Input(uint32_t index);
        [[nodiscard]] BlockNodeId Const(double value);

        /// The node of @p op over earlier nodes, as many as BlockOpArity(op)
        [[nodiscard]] BlockNodeId Apply(BlockOp op, BlockNodeId a);
        [[nodiscard]] BlockNodeId Apply(BlockOp op, BlockNodeId a, BlockNodeId b);
        [[nodiscard]] BlockNodeId Apply(BlockOp op, BlockNodeId a, BlockNodeId b, BlockNodeId c);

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

        Vector<BlockNode> _nodes;
        HashMap<BlockNode, BlockNodeId, BlockNodeHash> _ids;
    };

}  // namespace BECore
