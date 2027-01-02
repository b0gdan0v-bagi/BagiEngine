#include <BECore/Values/Programs/Blocks/FieldCompilerImpl.h>

namespace BECore::FieldTyping {

    namespace {

        CORE_ENUM(FieldFunction, uint8_t, Vec3, Dot, Cross, Length, Normalize)

        struct FunctionRow {
            StringView name;
            FieldFunction function = FieldFunction::Vec3;
            size_t arity = 0;
        };

        constexpr FunctionRow kFunctions[] = {
            {"vec3", FieldFunction::Vec3, 3}, {"dot", FieldFunction::Dot, 2}, {"cross", FieldFunction::Cross, 2}, {"length", FieldFunction::Length, 1}, {"normalize", FieldFunction::Normalize, 1},
        };

        [[nodiscard]] const FunctionRow* FindFunction(StringView name) {
            for (const FunctionRow& row : kFunctions) {
                if (row.name == name) {
                    return &row;
                }
            }
            return nullptr;
        }

    }  // namespace

    bool IsFieldFunction(StringView name) {
        return FindFunction(name) != nullptr;
    }

    PartResult Typer::Call(const ExprNode& node) {
        const StringView name{node.text.data(), node.text.size()};
        const FunctionRow* const row = FindFunction(name);
        if (row == nullptr) {
            return Fail(node, Format("unknown function '{}'", name));
        }
        if (node.argumentCount != row->arity) {
            return Fail(node, Format("'{}' takes {} arguments, found {}", name, row->arity, node.argumentCount));
        }
        const auto argument = [&](size_t place) -> const Part& { return _parts[_ast.arguments[node.firstArgument + place]]; };
        /// The refusal of an argument of another shape, at the argument
        const auto refuse = [&](size_t place, StringView expected) {
            return Fail(_ast[_ast.arguments[node.firstArgument + place]], Format("'{}' takes {}, found {}", name, expected, Described(argument(place))));
        };
        const FieldShape expected = row->function == FieldFunction::Vec3 ? FieldShape::Scalar : FieldShape::Vector;
        for (size_t place = 0; place < row->arity; ++place) {
            if (argument(place).shape != expected) {
                return refuse(place, expected == FieldShape::Scalar ? "numbers" : "vectors");
            }
        }

        switch (row->function) {
            case FieldFunction::Vec3:
                return Part{.shape = FieldShape::Vector, .nodes = {argument(0).nodes[0], argument(1).nodes[0], argument(2).nodes[0]}};
            case FieldFunction::Dot:
                return Dot(argument(0), argument(1));
            case FieldFunction::Cross:
                return Cross(argument(0), argument(1));
            case FieldFunction::Length:
                return Number(_graph.Apply(BlockOp::Sqrt, Dot(argument(0), argument(0)).nodes[0]));
            case FieldFunction::Normalize:
                return Normalize(argument(0));
        }
        return Fail(node, Format("unknown function '{}'", name));
    }

    Part Typer::Dot(const Part& first, const Part& second) {
        const Part products = Componentwise(BlockOp::Mul, first, second);
        BlockNodeId sum = products.nodes[0];
        for (size_t axis = 1; axis < kAxes; ++axis) {
            sum = _graph.Apply(BlockOp::Add, sum, products.nodes[axis]);
        }
        return Number(sum);
    }

    Part Typer::Cross(const Part& first, const Part& second) {
        Part result{.shape = FieldShape::Vector};
        for (size_t axis = 0; axis < kAxes; ++axis) {
            const size_t next = (axis + 1) % kAxes;
            const size_t last = (axis + 2) % kAxes;
            result.nodes[axis] = _graph.Apply(BlockOp::Sub, _graph.Apply(BlockOp::Mul, first.nodes[next], second.nodes[last]), _graph.Apply(BlockOp::Mul, first.nodes[last], second.nodes[next]));
        }
        return result;
    }

    Part Typer::Normalize(const Part& vector) {
        const BlockNodeId length = _graph.Apply(BlockOp::Sqrt, Dot(vector, vector).nodes[0]);
        const BlockNodeId zero = _graph.Const(0.0);
        const BlockNodeId positive = _graph.Apply(BlockOp::Gt, length, zero);
        Part result{.shape = FieldShape::Vector};
        for (size_t axis = 0; axis < kAxes; ++axis) {
            result.nodes[axis] = _graph.Apply(BlockOp::Select, positive, _graph.Apply(BlockOp::Div, vector.nodes[axis], length), zero);
        }
        return result;
    }

}  // namespace BECore::FieldTyping
