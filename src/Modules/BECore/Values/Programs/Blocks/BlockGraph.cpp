#include "BlockGraph.h"

#include <BECore/Math/NumberUtils.h>
#include <BECore/Values/Programs/Kernels.h>
#include <bit>

namespace BECore {

    namespace {

        template <typename TOperation>
        void Each(double* target, const double* a, size_t count, TOperation operation) {
            for (size_t cell = 0; cell < count; ++cell) {
                target[cell] = static_cast<double>(operation(a[cell]));
            }
        }

        template <typename TOperation>
        void Each(double* target, const double* a, const double* b, size_t count, TOperation operation) {
            for (size_t cell = 0; cell < count; ++cell) {
                target[cell] = static_cast<double>(operation(a[cell], b[cell]));
            }
        }

        template <typename TOperation>
        void Each(double* target, const double* a, const double* b, const double* c, size_t count, TOperation operation) {
            for (size_t cell = 0; cell < count; ++cell) {
                target[cell] = static_cast<double>(operation(a[cell], b[cell], c[cell]));
            }
        }

        [[nodiscard]] constexpr bool IsTrue(double value) {
            return value != 0.0;
        }

    }  // namespace

    size_t BlockOpArity(BlockOp op) {
        switch (op) {
            case BlockOp::Input:
            case BlockOp::Const:
                return 0;
            case BlockOp::Neg:
            case BlockOp::Not:
            case BlockOp::Abs:
            case BlockOp::Floor:
            case BlockOp::Ceil:
            case BlockOp::Round:
            case BlockOp::Sqrt:
            case BlockOp::Exp:
            case BlockOp::Log:
            case BlockOp::Log10:
            case BlockOp::Sin:
            case BlockOp::Cos:
            case BlockOp::Tan:
            case BlockOp::Asin:
            case BlockOp::Acos:
            case BlockOp::Atan:
                return 1;
            case BlockOp::Add:
            case BlockOp::Sub:
            case BlockOp::Mul:
            case BlockOp::Div:
            case BlockOp::Eq:
            case BlockOp::Ne:
            case BlockOp::Lt:
            case BlockOp::Le:
            case BlockOp::Gt:
            case BlockOp::Ge:
            case BlockOp::And:
            case BlockOp::Or:
            case BlockOp::Min:
            case BlockOp::Max:
            case BlockOp::Pow:
            case BlockOp::Atan2:
                return 2;
            case BlockOp::Select:
            case BlockOp::Lerp:
                return 3;
        }
        return 0;
    }

    void RunBlockOp(BlockOp op, double* target, const double* first, const double* second, const double* third, size_t count) {
        const auto unary = [&](auto operation) { Each(target, first, count, operation); };
        const auto binary = [&](auto operation) { Each(target, first, second, count, operation); };
        const auto ternary = [&](auto operation) { Each(target, first, second, third, count, operation); };
        switch (op) {
            case BlockOp::Input:
            case BlockOp::Const:
                ASSERT(false, "BlockGraph: an input or a constant is not run");
                break;
            case BlockOp::Neg:
                unary([](double a) { return Kernel::Neg::Apply(a); });
                break;
            case BlockOp::Not:
                unary([](double a) { return Kernel::Not::Apply(IsTrue(a)); });
                break;
            case BlockOp::Add:
                binary([](double a, double b) { return Kernel::Add::Apply(a, b); });
                break;
            case BlockOp::Sub:
                binary([](double a, double b) { return Kernel::Sub::Apply(a, b); });
                break;
            case BlockOp::Mul:
                binary([](double a, double b) { return Kernel::Mul::Apply(a, b); });
                break;
            case BlockOp::Div:
                binary([](double a, double b) { return Kernel::Div::Apply(a, b); });
                break;
            case BlockOp::Eq:
                binary([](double a, double b) { return Kernel::Eq::Apply(a, b); });
                break;
            case BlockOp::Ne:
                binary([](double a, double b) { return Kernel::Ne::Apply(a, b); });
                break;
            case BlockOp::Lt:
                binary([](double a, double b) { return Kernel::Lt::Apply(a, b); });
                break;
            case BlockOp::Le:
                binary([](double a, double b) { return Kernel::Le::Apply(a, b); });
                break;
            case BlockOp::Gt:
                binary([](double a, double b) { return Kernel::Gt::Apply(a, b); });
                break;
            case BlockOp::Ge:
                binary([](double a, double b) { return Kernel::Ge::Apply(a, b); });
                break;
            case BlockOp::And:
                binary([](double a, double b) { return Kernel::And::Apply(IsTrue(a), IsTrue(b)); });
                break;
            case BlockOp::Or:
                binary([](double a, double b) { return Kernel::Or::Apply(IsTrue(a), IsTrue(b)); });
                break;
            case BlockOp::Select:
                ternary([](double condition, double a, double b) { return Kernel::Select::Apply(IsTrue(condition), a, b); });
                break;
            case BlockOp::Min:
                binary([](double a, double b) { return Kernel::Min::Apply(a, b); });
                break;
            case BlockOp::Max:
                binary([](double a, double b) { return Kernel::Max::Apply(a, b); });
                break;
            case BlockOp::Abs:
                unary([](double a) { return Kernel::Abs::Apply(a); });
                break;
            case BlockOp::Floor:
                unary([](double a) { return Kernel::Floor::Apply(a); });
                break;
            case BlockOp::Ceil:
                unary([](double a) { return Kernel::Ceil::Apply(a); });
                break;
            case BlockOp::Round:
                unary([](double a) { return Kernel::Round::Apply(a); });
                break;
            case BlockOp::Sqrt:
                unary([](double a) { return Kernel::Sqrt::Apply(a); });
                break;
            case BlockOp::Pow:
                binary([](double a, double b) { return Kernel::Pow::Apply(a, b); });
                break;
            case BlockOp::Exp:
                unary([](double a) { return Kernel::Exp::Apply(a); });
                break;
            case BlockOp::Log:
                unary([](double a) { return Kernel::Log::Apply(a); });
                break;
            case BlockOp::Log10:
                unary([](double a) { return Kernel::Log10::Apply(a); });
                break;
            case BlockOp::Sin:
                unary([](double a) { return Kernel::Sin::Apply(a); });
                break;
            case BlockOp::Cos:
                unary([](double a) { return Kernel::Cos::Apply(a); });
                break;
            case BlockOp::Tan:
                unary([](double a) { return Kernel::Tan::Apply(a); });
                break;
            case BlockOp::Asin:
                unary([](double a) { return Kernel::Asin::Apply(a); });
                break;
            case BlockOp::Acos:
                unary([](double a) { return Kernel::Acos::Apply(a); });
                break;
            case BlockOp::Atan:
                unary([](double a) { return Kernel::Atan::Apply(a); });
                break;
            case BlockOp::Atan2:
                binary([](double y, double x) { return Kernel::Atan2::Apply(y, x); });
                break;
            case BlockOp::Lerp:
                ternary([](double from, double to, double weight) { return Kernel::Lerp::Apply(from, to, weight); });
                break;
        }
    }

    bool BlockNode::operator==(const BlockNode& other) const {
        return op == other.op && operands == other.operands && input == other.input && std::bit_cast<uint64_t>(value) == std::bit_cast<uint64_t>(other.value);
    }

    size_t BlockNodeHash::operator()(const BlockNode& node) const {
        size_t seed = +node.op;
        for (const BlockNodeId operand : node.operands) {
            HashCombine(seed, operand);
        }
        HashCombine(seed, node.input);
        HashCombine(seed, std::bit_cast<uint64_t>(node.value));
        return seed;
    }

    BlockNodeId BlockGraph::Input(uint32_t index) {
        return Intern({.op = BlockOp::Input, .input = index});
    }

    BlockNodeId BlockGraph::Const(double value) {
        return Intern({.op = BlockOp::Const, .value = value});
    }

    BlockNodeId BlockGraph::Apply(BlockOp op, BlockNodeId a) {
        ASSERT(BlockOpArity(op) == 1);
        return Build(op, {a, 0, 0});
    }

    BlockNodeId BlockGraph::Apply(BlockOp op, BlockNodeId a, BlockNodeId b) {
        ASSERT(BlockOpArity(op) == 2);
        return Build(op, {a, b, 0});
    }

    BlockNodeId BlockGraph::Apply(BlockOp op, BlockNodeId a, BlockNodeId b, BlockNodeId c) {
        ASSERT(BlockOpArity(op) == 3);
        return Build(op, {a, b, c});
    }

    const BlockNode& BlockGraph::operator[](BlockNodeId node) const {
        ASSERT(node < _nodes.size());
        return _nodes[node];
    }

    Vector<uint8_t> BlockGraph::Reachable(Span<const BlockNodeId> roots) const {
        Vector<uint8_t> reached(_nodes.size(), 0);
        for (const BlockNodeId root : roots) {
            ASSERT(root < _nodes.size());
            reached[root] = 1;
        }
        // From the last to the first: every reader of a node is marked before the node is reached
        for (size_t id = _nodes.size(); id-- > 0;) {
            if (reached[id] == 0) {
                continue;
            }
            for (size_t i = 0; i < BlockOpArity(_nodes[id].op); ++i) {
                reached[_nodes[id].operands[i]] = 1;
            }
        }
        return reached;
    }

    bool BlockGraph::IsConst(BlockNodeId node) const {
        return (*this)[node].op == BlockOp::Const;
    }

    bool BlockGraph::IsConst(BlockNodeId node, double value) const {
        return IsConst(node) && _nodes[node].value == value;
    }

    BlockNodeId BlockGraph::Build(BlockOp op, const Operands& operands) {
        const size_t arity = BlockOpArity(op);
        bool constant = true;
        Array<double, kMaxBlockOperands> values{};
        for (size_t i = 0; i < arity; ++i) {
            ASSERT(operands[i] < _nodes.size());
            constant = constant && IsConst(operands[i]);
            values[i] = _nodes[operands[i]].value;
        }
        if (constant) {
            double result = 0.0;
            RunBlockOp(op, &result, &values[0], &values[1], &values[2], 1);
            return Const(result);
        }
        if (const Optional<BlockNodeId> simpler = Simplify(op, operands)) {
            return *simpler;
        }
        BlockNode node{.op = op, .operands = operands};
        if (op == BlockOp::Add || op == BlockOp::Mul) {
            node.operands[0] = std::min(operands[0], operands[1]);
            node.operands[1] = std::max(operands[0], operands[1]);
        }
        return Intern(node);
    }

    Optional<BlockNodeId> BlockGraph::Simplify(BlockOp op, const Operands& operands) {
        const BlockNodeId a = operands[0];
        const BlockNodeId b = operands[1];
        switch (op) {
            case BlockOp::Add:
                if (IsConst(a, 0.0)) {
                    return b;
                }
                if (IsConst(b, 0.0)) {
                    return a;
                }
                break;
            case BlockOp::Sub:
                if (IsConst(b, 0.0)) {
                    return a;
                }
                break;
            case BlockOp::Mul:
                if (IsConst(a, 0.0) || IsConst(b, 0.0)) {
                    return Const(0.0);
                }
                if (IsConst(a, 1.0)) {
                    return b;
                }
                if (IsConst(b, 1.0)) {
                    return a;
                }
                break;
            case BlockOp::Div:
                if (IsConst(b, 1.0)) {
                    return a;
                }
                if (IsConst(a, 0.0)) {
                    return Const(0.0);
                }
                break;
            case BlockOp::Select:
                if (IsConst(a)) {
                    return IsTrue(_nodes[a].value) ? b : operands[2];
                }
                if (b == operands[2]) {
                    return b;
                }
                break;
            default:
                break;
        }
        return std::nullopt;
    }

    BlockNodeId BlockGraph::Intern(const BlockNode& node) {
        const auto [found, added] = _ids.insert({node, static_cast<BlockNodeId>(_nodes.size())});
        if (added) {
            _nodes.push_back(node);
        }
        return found->second;
    }

}  // namespace BECore
