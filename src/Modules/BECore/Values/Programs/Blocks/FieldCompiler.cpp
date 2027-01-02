#include "FieldCompiler.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/FieldCompilerImpl.h>
#include <BECore/Values/Programs/ExprParser.h>
#include <BECore/Values/Units/UnitCheck.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace FieldTyping {

        namespace {

            /// The place of the component @p member of a value of @p shape, when it has such a one
            [[nodiscard]] Optional<size_t> ComponentPlace(FieldShape shape, StringView member) {
                constexpr StringView kAxisNames = "xyz";
                // A tensor's component is its row and its column
                const size_t letters = shape == FieldShape::Vector ? 1 : 2;
                if (shape == FieldShape::Scalar || member.size() != letters) {
                    return {};
                }
                const size_t row = kAxisNames.find(member.front());
                const size_t column = kAxisNames.find(member.back());
                if (row == StringView::npos || column == StringView::npos) {
                    return {};
                }
                return shape == FieldShape::Vector ? row : TensorPlace(shape, row, column);
            }

            /// What a message says was expected after the dot
            [[nodiscard]] StringView ComponentNames(FieldShape shape) {
                switch (shape) {
                    case FieldShape::Scalar:
                        return "a component of a vector or a tensor";
                    case FieldShape::Vector:
                        return "a component x, y or z";
                    case FieldShape::SymTensor:
                        return "a component xx, yy, zz, yz, xz or xy";
                    case FieldShape::Matrix:
                        return "a component by row and column, as xy";
                }
                return "a component";
            }

        }  // namespace

        std::unexpected<ProgramError> Fail(const ExprNode& at, String message) {
            return std::unexpected(ProgramError{std::move(message), at.column});
        }

        StringView Described(const Part& part) {
            if (part.isBool) {
                return "a bool";
            }
            switch (part.shape) {
                case FieldShape::Scalar:
                    return "a number";
                case FieldShape::Vector:
                    return "a vector";
                case FieldShape::SymTensor:
                    return "a symmetric tensor";
                case FieldShape::Matrix:
                    return "a matrix";
            }
            return "a value";
        }

        Part Number(BlockNodeId node) {
            return {.shape = FieldShape::Scalar, .nodes = {node}};
        }

        Part Boolean(BlockNodeId node) {
            return {.isBool = true, .nodes = {node}};
        }

        Typer::Typer(const ExprAst& ast, const FieldLanguage& language, BlockGraph& graph) : _ast(ast), _language(language), _graph(graph) {
            const auto add = [&](FieldSource source, FieldShape shape, ArenaVector<uint32_t>& firsts) {
                firsts.push_back(static_cast<uint32_t>(_inputs.size()));
                for (size_t component = 0; component < ComponentCount(shape); ++component) {
                    _inputs.push_back({source, static_cast<uint8_t>(component)});
                }
            };
            for (size_t index = 0; index < language.variables.size(); ++index) {
                add({FieldSourceKind::Variable, static_cast<uint16_t>(index)}, language.variables[index].shape, _variableInputs);
            }
            for (size_t index = 0; index < language.operators.size(); ++index) {
                add({FieldSourceKind::Operator, static_cast<uint16_t>(index)}, language.operators[index].shape, _operatorInputs);
            }
        }

        Part Typer::Stored(FieldShape shape, uint32_t first) {
            Part part{.shape = shape};
            for (size_t component = 0; component < part.Components(); ++component) {
                part.nodes[component] = _graph.Input(first + static_cast<uint32_t>(component));
            }
            return part;
        }

        PartResult Typer::Run() {
            _parts.reserve(_ast.nodes.size());
            for (const ExprNode& node : _ast.nodes) {
                const PartResult part = Type(node);
                if (!part.has_value()) {
                    return part;
                }
                _parts.push_back(*part);
            }
            return _parts[_ast.root];
        }

        PartResult Typer::Type(const ExprNode& node) {
            switch (node.kind) {
                case ExprNodeKind::Number: {
                    const Optional<double> value = StringUtils::ParseNumber<double>(TextOf(node));
                    if (!value || !std::isfinite(*value)) {
                        return Fail(node, Format("the number '{}' is out of the range of a double", TextOf(node)));
                    }
                    return Number(_graph.Const(*value));
                }
                case ExprNodeKind::Name:
                    return Name(node);
                case ExprNodeKind::Member:
                    return Component(_parts[node.first], TextOf(node), node.column);
                case ExprNodeKind::Unary:
                    return Unary(node);
                case ExprNodeKind::Binary:
                    return Binary(node);
                case ExprNodeKind::Call:
                    return Call(node);
                case ExprNodeKind::Bool:
                    return Boolean(_graph.Const(node.boolValue ? 1.0 : 0.0));
                case ExprNodeKind::String:
                    return Fail(node, "expected a number or a vector, found a string");
                case ExprNodeKind::Index:
                    return Fail(node, "a field formula has no indexes: a component is written with a dot");
            }
            return Fail(node, "this is no part of a field formula");
        }

        Optional<Part> Typer::Lookup(StringView name) {
            for (size_t index = 0; index < _language.variables.size(); ++index) {
                if (_language.variables[index].name == name) {
                    return Stored(_language.variables[index].shape, _variableInputs[index]);
                }
            }
            for (const CompileConstant& constant : _language.constants) {
                if (constant.name == name) {
                    return Number(_graph.Const(constant.value));
                }
            }
            if (name == kPi) {
                return Number(_graph.Const(std::numbers::pi));
            }
            return {};
        }

        PartResult Typer::Name(const ExprNode& node) {
            const StringView name = TextOf(node);
            if (const Optional<Part> part = Lookup(name)) {
                return *part;
            }
            // `m.x` arrives as one dotted name
            const size_t dot = name.rfind('.');
            if (dot != StringView::npos) {
                if (const Optional<Part> base = Lookup(name.substr(0, dot))) {
                    return Component(*base, name.substr(dot + 1), node.column + static_cast<uint32_t>(dot));
                }
            }
            return Fail(node, Format("unknown name '{}': expected a variable, a constant or pi", name));
        }

        PartResult Typer::Component(const Part& base, StringView member, uint32_t column) {
            if (const Optional<size_t> place = ComponentPlace(base.shape, member)) {
                return Number(base.nodes[*place]);
            }
            return std::unexpected(ProgramError{Format("expected {}, found '.{}' of {}", ComponentNames(base.shape), member, Described(base)), column});
        }

        PartResult Typer::Unary(const ExprNode& node) {
            Part part = _parts[node.first];
            if (node.operation == ProgramOperation::Not) {
                if (!part.isBool) {
                    return Fail(node, Format("'!' takes a bool, found {}", Described(part)));
                }
                return Boolean(_graph.Apply(BlockOp::Not, part.nodes[0]));
            }
            if (part.isBool) {
                return Fail(node, "'-' takes no bool");
            }
            for (size_t component = 0; component < part.Components(); ++component) {
                part.nodes[component] = _graph.Apply(BlockOp::Neg, part.nodes[component]);
            }
            return part;
        }

        Part Typer::Componentwise(BlockOp op, const Part& left, const Part& right) {
            Part result{.shape = left.shape == FieldShape::Scalar ? right.shape : left.shape};
            for (size_t component = 0; component < result.Components(); ++component) {
                result.nodes[component] = _graph.Apply(op, left.At(component), right.At(component));
            }
            return result;
        }

        PartResult Typer::Binary(const ExprNode& node) {
            const Part& left = _parts[node.first];
            const Part& right = _parts[node.second];
            const StringView symbol = OperatorSymbol(node.operation);
            const auto compare = [&](BlockOp op) -> PartResult {
                if (!left.IsNumber() || !right.IsNumber()) {
                    return Fail(node, Format("'{}' compares two numbers, found {} and {}", symbol, Described(left), Described(right)));
                }
                return Boolean(_graph.Apply(op, left.nodes[0], right.nodes[0]));
            };
            const auto equal = [&](BlockOp op) -> PartResult {
                if (left.isBool != right.isBool || left.shape != FieldShape::Scalar || right.shape != FieldShape::Scalar) {
                    return Fail(node, Format("'{}' compares two numbers or two bools, found {} and {}", symbol, Described(left), Described(right)));
                }
                return Boolean(_graph.Apply(op, left.nodes[0], right.nodes[0]));
            };
            const auto logic = [&](BlockOp op) -> PartResult {
                if (!left.isBool || !right.isBool) {
                    return Fail(node, Format("'{}' takes two bools, found {} and {}", symbol, Described(left), Described(right)));
                }
                return Boolean(_graph.Apply(op, left.nodes[0], right.nodes[0]));
            };
            switch (node.operation) {
                case ProgramOperation::Add:
                case ProgramOperation::Sub:
                case ProgramOperation::Mul:
                case ProgramOperation::Div:
                    return Arithmetic(node, left, right);
                case ProgramOperation::Lt:
                    return compare(BlockOp::Lt);
                case ProgramOperation::Le:
                    return compare(BlockOp::Le);
                case ProgramOperation::Gt:
                    return compare(BlockOp::Gt);
                case ProgramOperation::Ge:
                    return compare(BlockOp::Ge);
                case ProgramOperation::Eq:
                    return equal(BlockOp::Eq);
                case ProgramOperation::Ne:
                    return equal(BlockOp::Ne);
                case ProgramOperation::And:
                    return logic(BlockOp::And);
                case ProgramOperation::Or:
                    return logic(BlockOp::Or);
                default:
                    return Fail(node, Format("'{}' is no operation of a field formula", symbol));
            }
        }

        PartResult Typer::Arithmetic(const ExprNode& node, const Part& left, const Part& right) {
            const StringView symbol = OperatorSymbol(node.operation);
            if (left.isBool || right.isBool) {
                return Fail(node, Format("'{}' takes no bool, found {} and {}", symbol, Described(left), Described(right)));
            }
            switch (node.operation) {
                case ProgramOperation::Mul:
                    if (left.shape != FieldShape::Scalar && right.shape != FieldShape::Scalar) {
                        return Fail(node, Format("'*' takes a number on one side at least, found {} and {}: dot and cross multiply vectors, ddot tensors", Described(left), Described(right)));
                    }
                    return Componentwise(BlockOp::Mul, left, right);
                case ProgramOperation::Div:
                    if (right.shape != FieldShape::Scalar) {
                        return Fail(node, Format("'/' divides by a number, found {}", Described(right)));
                    }
                    return Componentwise(BlockOp::Div, left, right);
                default:
                    if (left.shape != right.shape) {
                        return Fail(node, Format("'{}' takes two values of one shape, found {} and {}", symbol, Described(left), Described(right)));
                    }
                    return Componentwise(node.operation == ProgramOperation::Add ? BlockOp::Add : BlockOp::Sub, left, right);
            }
        }

    }  // namespace FieldTyping

    namespace {

        [[nodiscard]] std::unexpected<ProgramError> Refuse(String message) {
            return std::unexpected(ProgramError{std::move(message), 0});
        }

        /// The first name of the language that a formula could read in two ways
        [[nodiscard]] Optional<String> CollisionIn(const FieldLanguage& language) {
            ArenaVector<StringView> names;
            names.push_back(FieldTyping::kPi);
            const auto taken = [&](StringView name) { return FieldTyping::IsFieldFunction(name) || std::find(names.begin(), names.end(), name) != names.end(); };
            const auto claim = [&](StringView name) -> bool {
                if (taken(name)) {
                    return false;
                }
                names.push_back(name);
                return true;
            };
            for (const FieldVariable& variable : language.variables) {
                if (!claim(variable.name)) {
                    return Format("the language names '{}' twice, or as a function or pi", variable.name);
                }
            }
            for (const CompileConstant& constant : language.constants) {
                if (!claim(constant.name)) {
                    return Format("the language names '{}' twice, or as a function or pi", constant.name);
                }
            }
            // Operators of one name differ by their argument
            for (size_t index = 0; index < language.operators.size(); ++index) {
                const FieldOperator& call = language.operators[index];
                bool repeated = taken(call.name);
                for (size_t before = 0; before < index; ++before) {
                    repeated = repeated || (language.operators[before].name == call.name && language.operators[before].argument == call.argument);
                }
                if (repeated) {
                    return Format("the language names '{}' twice, or as a function or pi", call.name);
                }
            }
            return {};
        }

        /// An operator reads a stored field by its name, so one whose argument is no variable could not be called
        [[nodiscard]] Optional<String> UnknownArgumentIn(const FieldLanguage& language) {
            for (const FieldOperator& call : language.operators) {
                const auto isArgument = [&](const FieldVariable& variable) { return variable.name == call.argument; };
                if (!call.argument.empty() && std::none_of(language.variables.begin(), language.variables.end(), isArgument)) {
                    return Format("the operator '{}' takes '{}', which is no variable of the language", call.name, call.argument);
                }
            }
            return {};
        }

        /// What keeps the derivatives of @p request from being given, when something does
        [[nodiscard]] Optional<String> DerivativeFaultIn(const FieldLanguage& language, const FieldRequest& request) {
            if (!request.derivatives.empty() && request.result != FieldShape::Scalar) {
                return Format("derivatives are those of a number, but {} is asked as the result", FieldTyping::Described({.shape = request.result}));
            }
            for (const FieldSource source : request.derivatives) {
                const size_t count = source.kind == FieldSourceKind::Variable ? language.variables.size() : language.operators.size();
                if (source.index >= count) {
                    return Format("a derivative is asked by the source {}, but the language has {} of its kind", source.index, count);
                }
            }
            return {};
        }

        [[nodiscard]] FieldShape ShapeOf(const FieldLanguage& language, FieldSource source) {
            return source.kind == FieldSourceKind::Variable ? language.variables[source.index].shape : language.operators[source.index].shape;
        }

        /// What keeps the units of a typed formula from giving @p expected, when something does
        [[nodiscard]] Optional<ProgramError> UnitFaultIn(const FieldLanguage& language, const ExprAst& ast, const Dimension& expected) {
            const auto name = [&](StringView asked) -> Optional<Dimension> {
                for (const FieldVariable& variable : language.variables) {
                    if (variable.name == asked) {
                        return variable.dimension;
                    }
                }
                const auto isAsked = [&](const CompileConstant& constant) { return constant.name == asked; };
                if (asked == FieldTyping::kPi || std::any_of(language.constants.begin(), language.constants.end(), isAsked)) {
                    return Dimension{};
                }
                return {};
            };
            const auto called = [&](StringView asked, StringView argument) -> Optional<Dimension> {
                for (const FieldOperator& call : language.operators) {
                    if (call.name == asked && call.argument == argument) {
                        return call.dimension;
                    }
                }
                return {};
            };
            return CheckFieldDimensions(ast, expected, name, called);
        }

        /// The input of the graph that stands for a component of @p source, a source of the language: each has one
        [[nodiscard]] uint32_t InputOf(Span<const FieldInput> inputs, FieldSource source, size_t component) {
            const auto stands = [&](const FieldInput& input) { return input.source == source && input.component == component; };
            const auto found = std::find_if(inputs.begin(), inputs.end(), stands);
            ASSERT(found != inputs.end());
            return static_cast<uint32_t>(found - inputs.begin());
        }

        /// The derivative by one component of a source of @p shape, as FieldRequest::derivatives states it
        [[nodiscard]] BlockNodeId DerivativeBy(BlockGraph& graph, BlockNodeId value, uint32_t input, FieldShape shape, size_t component) {
            const BlockNodeId partial = graph.Derivative(value, input);
            // A stored off-diagonal of a symmetric tensor stands for two of the nine, which share its partial
            const bool shared = shape == FieldShape::SymTensor && component >= FieldTyping::kAxes;
            constexpr double kShare = 0.5;
            return shared ? graph.Apply(BlockOp::Mul, partial, graph.Const(kShare)) : partial;
        }

    }  // namespace

    std::expected<FieldProgram, ProgramError> CompileField(const FieldLanguage& language, const FieldRequest& request) {
        // The tree of the parser, the typer's lists and the outputs are on the scratch arena: nothing of them outlives this scope
        const ScratchScope scope;
        constexpr size_t kMaxSources = std::numeric_limits<uint16_t>::max();
        if (language.variables.size() > kMaxSources || language.operators.size() > kMaxSources) {
            return Refuse(Format("the language has more than {} variables or operators", kMaxSources));
        }
        if (Optional<String> collision = CollisionIn(language)) {
            return Refuse(std::move(*collision));
        }
        if (Optional<String> fault = UnknownArgumentIn(language)) {
            return Refuse(std::move(*fault));
        }
        if (Optional<String> fault = DerivativeFaultIn(language, request)) {
            return Refuse(std::move(*fault));
        }
        const std::expected<ExprAst, ProgramError> ast = ParseExpression(request.text);
        if (!ast.has_value()) {
            return std::unexpected(ast.error());
        }

        BlockGraph graph;
        FieldTyping::Typer typer(*ast, language, graph);
        const FieldTyping::PartResult value = typer.Run();
        if (!value.has_value()) {
            return std::unexpected(value.error());
        }
        if (value->isBool || value->shape != request.result) {
            return Refuse(Format("expected {} as the result, found {}", FieldTyping::Described({.shape = request.result}), FieldTyping::Described(*value)));
        }
        if (request.dimension) {
            if (Optional<ProgramError> fault = UnitFaultIn(language, *ast, *request.dimension)) {
                return std::unexpected(std::move(*fault));
            }
        }
        // The value and its derivatives are lowered together, so what they have in common is computed once
        ArenaVector<BlockNodeId> outputs(value->nodes.begin(), value->nodes.begin() + value->Components());
        ArenaVector<FieldShape> derivatives;
        for (const FieldSource source : request.derivatives) {
            const FieldShape shape = ShapeOf(language, source);
            derivatives.push_back(shape);
            for (size_t component = 0; component < ComponentCount(shape); ++component) {
                outputs.push_back(DerivativeBy(graph, value->nodes[0], InputOf(typer.Inputs(), source, component), shape, component));
            }
        }
        if (graph.Overflowed()) {
            return Refuse(Format("the formula is too large: it needs more than {} operations", BlockGraph::kMaxNodes));
        }

        Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(outputs.data(), outputs.size()));
        if (!program) {
            return Refuse(Format("the formula is too large: its program needs more than {} registers or {} instructions", BlockProgram::kMaxRegisters, BlockProgram::kMaxInstructions));
        }
        return FieldProgram(std::move(*program), typer.Inputs(), request.result, Span<const FieldShape>(derivatives.data(), derivatives.size()));
    }

}  // namespace BECore
