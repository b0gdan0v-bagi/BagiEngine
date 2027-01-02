#include <BECore/Values/Programs/Blocks/FieldCompilerImpl.h>

namespace BECore::FieldTyping {

    namespace {

        /// How a function types its arguments; Unary and Binary are the operation of their row on numbers
        CORE_ENUM(FieldFunction, uint8_t, Unary, Binary, Clamp, Pow, Lerp, Select, Vec3, Dot, Cross, Length, Normalize, Trace, DoubleDot)

        struct FunctionRow {
            StringView name;
            FieldFunction function = FieldFunction::Unary;
            size_t arity = 0;
            /// Unary and Binary
            BlockOp op = BlockOp::Const;
        };

        constexpr FunctionRow kFunctions[] = {
            {"abs", FieldFunction::Unary, 1, BlockOp::Abs},
            {"floor", FieldFunction::Unary, 1, BlockOp::Floor},
            {"ceil", FieldFunction::Unary, 1, BlockOp::Ceil},
            {"round", FieldFunction::Unary, 1, BlockOp::Round},
            {"sqrt", FieldFunction::Unary, 1, BlockOp::Sqrt},
            {"exp", FieldFunction::Unary, 1, BlockOp::Exp},
            {"log", FieldFunction::Unary, 1, BlockOp::Log},
            {"log10", FieldFunction::Unary, 1, BlockOp::Log10},
            {"sin", FieldFunction::Unary, 1, BlockOp::Sin},
            {"cos", FieldFunction::Unary, 1, BlockOp::Cos},
            {"tan", FieldFunction::Unary, 1, BlockOp::Tan},
            {"asin", FieldFunction::Unary, 1, BlockOp::Asin},
            {"acos", FieldFunction::Unary, 1, BlockOp::Acos},
            {"atan", FieldFunction::Unary, 1, BlockOp::Atan},
            {"atan2", FieldFunction::Binary, 2, BlockOp::Atan2},
            {"min", FieldFunction::Binary, 2, BlockOp::Min},
            {"max", FieldFunction::Binary, 2, BlockOp::Max},
            {"clamp", FieldFunction::Clamp, 3},
            {"pow", FieldFunction::Pow, 2},
            {"lerp", FieldFunction::Lerp, 3},
            {"select", FieldFunction::Select, 3},
            {"vec3", FieldFunction::Vec3, 3},
            {"dot", FieldFunction::Dot, 2},
            {"cross", FieldFunction::Cross, 2},
            {"length", FieldFunction::Length, 1},
            {"normalize", FieldFunction::Normalize, 1},
            {"trace", FieldFunction::Trace, 1},
            {"ddot", FieldFunction::DoubleDot, 2},
        };

        /// The largest literal exponent of `pow` that is written out
        constexpr uint32_t kMaxPower = 16;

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
        const StringView name = TextOf(node);
        const FunctionRow* const row = FindFunction(name);
        if (row == nullptr) {
            return Operator(node);
        }
        if (node.argumentCount != row->arity) {
            return Fail(node, Format("'{}' takes {} arguments, found {}", name, row->arity, node.argumentCount));
        }
        const auto argument = [&](size_t place) -> const Part& { return _parts[_ast.arguments[node.firstArgument + place]]; };
        const auto argumentNode = [&](size_t place) -> const ExprNode& { return _ast[_ast.arguments[node.firstArgument + place]]; };
        /// The refusal of an argument of another type, at the argument
        const auto refuse = [&](size_t place, StringView expected) { return Fail(argumentNode(place), Format("'{}' takes {}, found {}", name, expected, Described(argument(place)))); };

        // What every argument has to be; the functions whose arguments may be of several shapes check their own
        const bool checksItsOwn = row->function == FieldFunction::Lerp || row->function == FieldFunction::Select || row->function == FieldFunction::Trace || row->function == FieldFunction::DoubleDot;
        if (!checksItsOwn) {
            const bool vectors = row->function == FieldFunction::Dot || row->function == FieldFunction::Cross || row->function == FieldFunction::Length || row->function == FieldFunction::Normalize;
            for (size_t place = 0; place < row->arity; ++place) {
                if (argument(place).isBool || argument(place).shape != (vectors ? FieldShape::Vector : FieldShape::Scalar)) {
                    return refuse(place, vectors ? "vectors" : "numbers");
                }
            }
        }

        switch (row->function) {
            case FieldFunction::Unary:
                return Number(_graph.Apply(row->op, argument(0).nodes[0]));
            case FieldFunction::Binary:
                return Number(_graph.Apply(row->op, argument(0).nodes[0], argument(1).nodes[0]));
            case FieldFunction::Clamp: {
                // What Kernel::Clamp computes, out of operations
                const BlockNodeId value = argument(0).nodes[0];
                const BlockNodeId low = argument(1).nodes[0];
                const BlockNodeId high = argument(2).nodes[0];
                const BlockNodeId bounded = _graph.Apply(BlockOp::Min, _graph.Apply(BlockOp::Max, value, low), high);
                return Number(_graph.Apply(BlockOp::Select, _graph.Apply(BlockOp::Gt, low, high), low, bounded));
            }
            case FieldFunction::Pow:
                return Power(argument(0), argument(1), argumentNode(1));
            case FieldFunction::Lerp: {
                if (argument(0).isBool) {
                    return refuse(0, "two values of one shape");
                }
                if (argument(1).isBool || argument(1).shape != argument(0).shape) {
                    return refuse(1, "two values of one shape");
                }
                if (!argument(2).IsNumber()) {
                    return refuse(2, "a number as the weight");
                }
                Part result{.shape = argument(0).shape};
                for (size_t component = 0; component < result.Components(); ++component) {
                    result.nodes[component] = _graph.Apply(BlockOp::Lerp, argument(0).nodes[component], argument(1).nodes[component], argument(2).nodes[0]);
                }
                return result;
            }
            case FieldFunction::Select: {
                if (!argument(0).isBool) {
                    return refuse(0, "a bool as the condition");
                }
                if (argument(1).isBool) {
                    return refuse(1, "two values of one shape");
                }
                if (argument(2).isBool || argument(2).shape != argument(1).shape) {
                    return refuse(2, "two values of one shape");
                }
                Part result{.shape = argument(1).shape};
                for (size_t component = 0; component < result.Components(); ++component) {
                    result.nodes[component] = _graph.Apply(BlockOp::Select, argument(0).nodes[0], argument(1).nodes[component], argument(2).nodes[component]);
                }
                return result;
            }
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
            case FieldFunction::Trace:
                if (!argument(0).IsTensor()) {
                    return refuse(0, "a tensor");
                }
                return Trace(argument(0));
            case FieldFunction::DoubleDot:
                if (!argument(0).IsTensor()) {
                    return refuse(0, "two tensors of one shape");
                }
                if (argument(1).shape != argument(0).shape) {
                    return refuse(1, "two tensors of one shape");
                }
                return DoubleDot(argument(0), argument(1));
        }
        return Fail(node, Format("unknown function '{}'", name));
    }

    PartResult Typer::Operator(const ExprNode& node) {
        const StringView name = TextOf(node);
        // The argument is a stored field by its name, never a formula: the operator is the host's C++ over that array
        const ExprNode* const only = node.argumentCount == 1 ? &_ast[_ast.arguments[node.firstArgument]] : nullptr;
        const StringView given = only != nullptr && only->kind == ExprNodeKind::Name ? TextOf(*only) : StringView{};

        String forms;
        for (size_t index = 0; index < _language.operators.size(); ++index) {
            const FieldOperator& call = _language.operators[index];
            if (call.name != name) {
                continue;
            }
            if (call.argument.empty() ? node.argumentCount == 0 : call.argument == given) {
                return Stored(call.shape, _operatorInputs[index]);
            }
            forms += Format("{}{}({})", forms.empty() ? "" : " or ", name, call.argument);
        }
        if (forms.empty()) {
            return Fail(node, Format("unknown function '{}'", name));
        }
        return Fail(only != nullptr ? *only : node, Format("expected {}: an operator takes the name of its field or nothing", forms));
    }

    Part Typer::Trace(const Part& tensor) {
        BlockNodeId sum = _graph.Const(0.0);
        for (size_t axis = 0; axis < kAxes; ++axis) {
            sum = _graph.Apply(BlockOp::Add, sum, tensor.nodes[TensorPlace(tensor.shape, axis, axis)]);
        }
        return Number(sum);
    }

    Part Typer::DoubleDot(const Part& first, const Part& second) {
        BlockNodeId sum = _graph.Const(0.0);
        for (size_t row = 0; row < kAxes; ++row) {
            for (size_t column = 0; column < kAxes; ++column) {
                const size_t place = TensorPlace(first.shape, row, column);
                sum = _graph.Apply(BlockOp::Add, sum, _graph.Apply(BlockOp::Mul, first.nodes[place], second.nodes[place]));
            }
        }
        return Number(sum);
    }

    Part Typer::Power(const Part& base, const Part& exponent, const ExprNode& exponentNode) {
        Optional<uint32_t> power;
        if (exponentNode.kind == ExprNodeKind::Number && !exponentNode.isFloat) {
            power = StringUtils::ParseNumber<uint32_t>(StringView{exponentNode.text.data(), exponentNode.text.size()});
        }
        if (!power || *power > kMaxPower) {
            return Number(_graph.Apply(BlockOp::Pow, base.nodes[0], exponent.nodes[0]));
        }
        BlockNodeId result = *power == 0 ? _graph.Const(1.0) : base.nodes[0];
        for (uint32_t factor = 1; factor < *power; ++factor) {
            result = _graph.Apply(BlockOp::Mul, result, base.nodes[0]);
        }
        return Number(result);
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
