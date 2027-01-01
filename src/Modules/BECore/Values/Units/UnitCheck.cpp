#include "UnitCheck.h"

#include <BECore/Values/Programs/ExprFunctions.h>

namespace BECore {

    namespace {

        struct Measure {
            Dimension dimension;
            /// A written zero, or what is made of zeros alone: it takes the dimension of what it is added to or compared with
            bool isZero = false;
        };

        String Describe(const Dimension& dimension) {
            return dimension.IsNone() ? String{"no unit"} : DimensionText(dimension);
        }

        /// Whether the check has a rule for the function; the vector and saturating ones have none
        bool HasRule(const ExprFunction& function) {
            if (function.shape == ExprFunctionShape::Pack) {
                return false;
            }
            if (function.shape == ExprFunctionShape::Convert) {
                return true;
            }
            switch (function.operation) {
                case ProgramOperation::AddSat:
                case ProgramOperation::MulSat:
                case ProgramOperation::ShlSat:
                case ProgramOperation::Dot:
                case ProgramOperation::Length:
                case ProgramOperation::Normalize:
                    return false;
                default:
                    return true;
            }
        }

        class DimensionCheck {
        public:
            using Result = std::expected<Measure, ProgramError>;

            DimensionCheck(const ExprAst& ast, FunctionRef<Optional<Dimension>(StringView)> lookup) : _ast(ast), _lookup(lookup) {}

            std::expected<Dimension, ProgramError> Check() {
                // Calls first: the arguments of a function with no rule would otherwise be blamed before the function is
                for (const ExprNode& node : _ast.nodes) {
                    if (node.kind == ExprNodeKind::Call) {
                        if (Optional<ProgramError> refused = RefuseCall(node)) {
                            return std::unexpected(std::move(*refused));
                        }
                    }
                }
                // Operands are earlier nodes, so one pass in node order finds each of them measured
                for (const ExprNode& node : _ast.nodes) {
                    Result measure = MeasureOf(node);
                    if (!measure) {
                        return std::unexpected(std::move(measure).error());
                    }
                    _measures.push_back(*measure);
                }
                return _measures[_ast.root].dimension;
            }

        private:
            static std::unexpected<ProgramError> Fail(uint32_t column, String message) {
                return std::unexpected(ProgramError{std::move(message), column});
            }

            static Optional<ProgramError> RefuseCall(const ExprNode& node) {
                const StringView name{node.text};
                const ExprFunction* function = FindExprFunction(name);
                if (function == nullptr || !HasRule(*function)) {
                    return ProgramError{Format("'{}' has no unit rule: a calculation with units cannot call it", name), node.column};
                }
                // `min` and `max` of a list end here too
                if (node.argumentCount != function->arity) {
                    return ProgramError{Format("'{}' takes {} arguments in a calculation with units", name, function->arity), node.column};
                }
                return std::nullopt;
            }

            [[nodiscard]] ExprNodeId Argument(const ExprNode& call, uint32_t index) const {
                return _ast.arguments[call.firstArgument + index];
            }

            [[nodiscard]] Result Dimensionless(ExprNodeId id, StringView what) const {
                const Dimension& dimension = _measures[id].dimension;
                if (!dimension.IsNone()) {
                    return Fail(_ast[id].column, Format("{} takes a value with no unit, found {}", what, Describe(dimension)));
                }
                return Measure{};
            }

            /// The one dimension of two values, a zero agreeing with any
            static Result Agree(const Measure& left, const Measure& right, uint32_t column, StringView what) {
                if (left.isZero) {
                    return right;
                }
                if (right.isZero) {
                    return left;
                }
                return Same(left, right, column, what);
            }

            static Result Same(const Measure& left, const Measure& right, uint32_t column, StringView what) {
                if (left.dimension != right.dimension) {
                    return Fail(column, Format("{} needs one unit, found {} and {}", what, Describe(left.dimension), Describe(right.dimension)));
                }
                return Measure{left.dimension};
            }

            Result MeasureOf(const ExprNode& node) {
                switch (node.kind) {
                    case ExprNodeKind::Number: {
                        const Optional<double> value = StringUtils::ParseNumber<double>(node.text);
                        return Measure{{}, value && *value == 0.0};
                    }
                    case ExprNodeKind::Bool:
                        return Measure{};
                    case ExprNodeKind::Name: {
                        const Optional<Dimension> dimension = _lookup(node.text);
                        if (!dimension) {
                            return Fail(node.column, Format("unknown name '{}'", StringView{node.text}));
                        }
                        return Measure{*dimension};
                    }
                    case ExprNodeKind::Unary:
                        if (node.operation == ProgramOperation::Neg) {
                            return _measures[node.first];
                        }
                        return Dimensionless(node.first, "'!'");
                    case ExprNodeKind::Binary:
                        return MeasureBinary(node);
                    case ExprNodeKind::Call:
                        return MeasureCall(node);
                    case ExprNodeKind::String:
                        return Fail(node.column, "a text has no unit rule: a calculation with units cannot use it");
                    case ExprNodeKind::Member:
                        return Fail(node.column, Format("'.{}' has no unit rule: a calculation with units cannot read a member", StringView{node.text}));
                    case ExprNodeKind::Index:
                        return Fail(node.column, "'[]' has no unit rule: a calculation with units cannot index");
                }
                return Fail(node.column, "no unit rule");
            }

            Result MeasureBinary(const ExprNode& node) const {
                const Measure& left = _measures[node.first];
                const Measure& right = _measures[node.second];
                const String what = Format("'{}'", OperatorSymbol(node.operation));
                switch (node.operation) {
                    case ProgramOperation::Add:
                    case ProgramOperation::Sub:
                        return Agree(left, right, node.column, what);
                    case ProgramOperation::Mul:
                    case ProgramOperation::Div: {
                        const Optional<Dimension> combined =
                            node.operation == ProgramOperation::Mul ? MultiplyDimensions(left.dimension, right.dimension) : DivideDimensions(left.dimension, right.dimension);
                        if (!combined) {
                            return Fail(node.column, Format("{} gives a unit whose powers are out of range", what));
                        }
                        return Measure{*combined};
                    }
                    case ProgramOperation::Eq:
                    case ProgramOperation::Ne:
                    case ProgramOperation::Lt:
                    case ProgramOperation::Le:
                    case ProgramOperation::Gt:
                    case ProgramOperation::Ge: {
                        const Result compared = Agree(left, right, node.column, what);
                        if (!compared) {
                            return compared;
                        }
                        return Measure{};
                    }
                    case ProgramOperation::And:
                    case ProgramOperation::Or: {
                        const Result first = Dimensionless(node.first, what);
                        return first ? Dimensionless(node.second, what) : first;
                    }
                    default:
                        return Fail(node.column, Format("{} has no unit rule: a calculation with units cannot use it", what));
                }
            }

            Result MeasureCall(const ExprNode& node) const {
                // `RefuseCall` has checked the name and the count of arguments
                const ExprFunction& function = *FindExprFunction(node.text);
                const String what = Format("'{}'", function.name);
                const ExprNodeId first = Argument(node, 0);
                if (function.shape == ExprFunctionShape::Convert) {
                    return Dimensionless(first, what);
                }
                switch (function.operation) {
                    case ProgramOperation::Abs:
                        return _measures[first];
                    case ProgramOperation::Min:
                    case ProgramOperation::Max:
                    case ProgramOperation::Clamp: {
                        Result agreed = _measures[first];
                        for (uint32_t i = 1; agreed && i < node.argumentCount; ++i) {
                            const ExprNodeId next = Argument(node, i);
                            agreed = Agree(*agreed, _measures[next], _ast[next].column, what);
                        }
                        return agreed;
                    }
                    case ProgramOperation::Select: {
                        const Result condition = Dimensionless(first, "the condition of 'select'");
                        const ExprNodeId otherwise = Argument(node, 2);
                        return condition ? Agree(_measures[Argument(node, 1)], _measures[otherwise], _ast[otherwise].column, what) : condition;
                    }
                    case ProgramOperation::Lerp: {
                        const ExprNodeId end = Argument(node, 1);
                        const Result ends = Same(_measures[first], _measures[end], _ast[end].column, what);
                        const Result weight = Dimensionless(Argument(node, 2), "the weight of 'lerp'");
                        if (!ends) {
                            return ends;
                        }
                        return weight ? ends : weight;
                    }
                    case ProgramOperation::Atan2: {
                        const ExprNodeId x = Argument(node, 1);
                        const Result sides = Same(_measures[first], _measures[x], _ast[x].column, what);
                        if (!sides) {
                            return sides;
                        }
                        return Measure{};
                    }
                    case ProgramOperation::Sqrt: {
                        const Optional<Dimension> root = RaiseDimension(_measures[first].dimension, 0.5);
                        if (!root) {
                            return Fail(node.column, Format("'sqrt' of {} would need a quarter power of a unit", Describe(_measures[first].dimension)));
                        }
                        return Measure{*root};
                    }
                    case ProgramOperation::Pow:
                        return MeasurePower(first, Argument(node, 1));
                    default:
                        // floor, ceil, round, the exponential, logarithms and trigonometry: a rounded value would depend on its unit, the others are series of their argument
                        return Dimensionless(first, what);
                }
            }

            Result MeasurePower(ExprNodeId base, ExprNodeId exponent) const {
                const Result checked = Dimensionless(exponent, "the exponent of 'pow'");
                if (!checked) {
                    return checked;
                }
                const Dimension& dimension = _measures[base].dimension;
                if (dimension.IsNone()) {
                    return Measure{};
                }
                const Optional<double> power = WrittenNumber(exponent);
                if (!power) {
                    return Fail(_ast[exponent].column, Format("'pow' of a value in {} needs a number written as the exponent", Describe(dimension)));
                }
                const Optional<Dimension> raised = RaiseDimension(dimension, *power);
                if (!raised) {
                    return Fail(_ast[exponent].column, Format("'pow' of {} by {} gives a power of a unit that is not whole or half, or is out of range", Describe(dimension), *power));
                }
                return Measure{*raised};
            }

            /// The value of a literal with any number of minus signs before it
            [[nodiscard]] Optional<double> WrittenNumber(ExprNodeId id) const {
                double sign = 1.0;
                while (_ast[id].kind == ExprNodeKind::Unary && _ast[id].operation == ProgramOperation::Neg) {
                    sign = -sign;
                    id = _ast[id].first;
                }
                if (_ast[id].kind != ExprNodeKind::Number) {
                    return std::nullopt;
                }
                const Optional<double> value = StringUtils::ParseNumber<double>(_ast[id].text);
                return value ? Optional<double>{sign * *value} : std::nullopt;
            }

            const ExprAst& _ast;
            FunctionRef<Optional<Dimension>(StringView)> _lookup;
            SmallVector<Measure, 64> _measures;
        };

    }  // namespace

    std::expected<Dimension, ProgramError> CheckDimensions(const ExprAst& ast, FunctionRef<Optional<Dimension>(StringView)> lookup) {
        return DimensionCheck{ast, lookup}.Check();
    }

}  // namespace BECore
