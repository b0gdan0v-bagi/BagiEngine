#include "Notation.h"

#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/ExprFunctions.h>
#include <BECore/Values/Units/UnitText.h>

namespace BECore {

    namespace {

        /// How tightly a node binds, the loosest first. The comparisons are one level: `a < b == c` would read as a chain
        CORE_ENUM(Binding, uint8_t, Or, And, Comparison, Sum, Product, Unary, Atom)

        NotationNode MakeLeaf(NotationKind kind, StringView text) {
            NotationNode node;
            node.kind = kind;
            node.text = String(text);
            return node;
        }

        template <typename... TChildren>
        NotationNode MakeNode(NotationKind kind, TChildren&&... children) {
            NotationNode node;
            node.kind = kind;
            node.children.reserve(sizeof...(children));
            (node.children.push_back(std::forward<TChildren>(children)), ...);
            return node;
        }

        NotationNode Fenced(NotationFence fence, NotationNode content) {
            NotationNode node = MakeNode(NotationKind::Fence, std::move(content));
            node.fence = fence;
            return node;
        }

        Binding BindingOfSign(NotationSign sign) {
            switch (sign) {
                case NotationSign::Plus:
                case NotationSign::Minus:
                    return Binding::Sum;
                case NotationSign::Dot:
                case NotationSign::Slash:
                    return Binding::Product;
                case NotationSign::Negate:
                case NotationSign::Not:
                    return Binding::Unary;
                case NotationSign::And:
                    return Binding::And;
                case NotationSign::Or:
                    return Binding::Or;
                case NotationSign::Equal:
                case NotationSign::NotEqual:
                case NotationSign::Less:
                case NotationSign::LessEqual:
                case NotationSign::Greater:
                case NotationSign::GreaterEqual:
                    return Binding::Comparison;
            }
            return Binding::Atom;
        }

        Binding BindingOf(const NotationNode& node) {
            if (node.kind == NotationKind::Number) {
                return StringView{node.text}.starts_with('-') ? Binding::Unary : Binding::Atom;
            }
            if (node.kind != NotationKind::Row || node.children.empty()) {
                return Binding::Atom;
            }
            if (node.children.front().kind == NotationKind::Sign) {
                return Binding::Unary;
            }
            if (node.children.size() == 1) {
                return BindingOf(node.children.front());
            }
            return BindingOfSign(node.children[1].sign);
        }

        bool StartsWithMinus(const NotationNode& node) {
            switch (node.kind) {
                case NotationKind::Number:
                    return StringView{node.text}.starts_with('-');
                case NotationKind::Sign:
                    return node.sign == NotationSign::Negate || node.sign == NotationSign::Minus;
                case NotationKind::Row:
                case NotationKind::Quantity:
                    return !node.children.empty() && StartsWithMinus(node.children.front());
                default:
                    return false;
            }
        }

        NotationNode Parenthesized(NotationNode node, bool needed) {
            return needed ? Fenced(NotationFence::Parentheses, std::move(node)) : node;
        }

        /// Anything but a symbol or a plain number would let the exponent bind to its last part
        NotationNode PowerBase(NotationNode node) {
            const bool plain = node.kind == NotationKind::Symbol || (node.kind == NotationKind::Number && !StartsWithMinus(node));
            return Parenthesized(std::move(node), !plain);
        }

        Optional<NotationSign> SignOf(ProgramOperation operation) {
            switch (operation) {
                case ProgramOperation::Add:
                    return NotationSign::Plus;
                case ProgramOperation::Sub:
                    return NotationSign::Minus;
                case ProgramOperation::Mul:
                    return NotationSign::Dot;
                case ProgramOperation::Eq:
                    return NotationSign::Equal;
                case ProgramOperation::Ne:
                    return NotationSign::NotEqual;
                case ProgramOperation::Lt:
                    return NotationSign::Less;
                case ProgramOperation::Le:
                    return NotationSign::LessEqual;
                case ProgramOperation::Gt:
                    return NotationSign::Greater;
                case ProgramOperation::Ge:
                    return NotationSign::GreaterEqual;
                case ProgramOperation::And:
                    return NotationSign::And;
                case ProgramOperation::Or:
                    return NotationSign::Or;
                default:
                    return std::nullopt;
            }
        }

        /// The name a function is set with where mathematics has its own
        StringView FunctionName(const ExprFunction& function) {
            if (function.shape == ExprFunctionShape::SameType) {
                switch (function.operation) {
                    case ProgramOperation::Log:
                        return "ln";
                    case ProgramOperation::Log10:
                        return "log";
                    case ProgramOperation::Asin:
                        return "arcsin";
                    case ProgramOperation::Acos:
                        return "arccos";
                    case ProgramOperation::Atan:
                        return "arctan";
                    default:
                        break;
                }
            }
            return function.name;
        }

        /// Recurses by the tree of the formula, so the height `ExprLimits` allows bounds the stack
        class NotationBuilder {
        public:
            NotationBuilder(const ExprAst& ast, FunctionRef<NotationNode(StringView)> name) : _ast(ast), _name(name) {}

            Optional<NotationNode> Build(ExprNodeId id) const {
                const ExprNode& node = _ast[id];
                switch (node.kind) {
                    case ExprNodeKind::Number:
                        return MakeNumber(node.text);
                    case ExprNodeKind::Bool:
                        return MakeLeaf(NotationKind::Word, node.boolValue ? "true" : "false");
                    case ExprNodeKind::Name: {
                        const StringView name{node.text};
                        // A dotted path reads a member
                        if (name.find('.') != StringView::npos) {
                            return std::nullopt;
                        }
                        return name == "pi" ? NameSymbol(name) : _name(name);
                    }
                    case ExprNodeKind::Unary:
                        return BuildUnary(node);
                    case ExprNodeKind::Binary:
                        return BuildBinary(node);
                    case ExprNodeKind::Call:
                        return BuildCall(node);
                    case ExprNodeKind::String:
                    case ExprNodeKind::Member:
                    case ExprNodeKind::Index:
                        return std::nullopt;
                }
                return std::nullopt;
            }

        private:
            Optional<NotationNode> BuildUnary(const ExprNode& node) const {
                Optional<NotationNode> operand = Build(node.first);
                if (!operand) {
                    return std::nullopt;
                }
                const bool negates = node.operation == ProgramOperation::Neg;
                // A minus before a product is the minus of the product, a `not` takes only what follows it
                const bool looser = BindingOf(*operand) < (negates ? Binding::Product : Binding::Unary);
                const bool parentheses = looser || StartsWithMinus(*operand);
                return MakeNode(NotationKind::Row, MakeSign(negates ? NotationSign::Negate : NotationSign::Not), Parenthesized(std::move(*operand), parentheses));
            }

            Optional<NotationNode> BuildBinary(const ExprNode& node) const {
                Optional<NotationNode> left = Build(node.first);
                Optional<NotationNode> right = Build(node.second);
                if (!left || !right) {
                    return std::nullopt;
                }
                if (node.operation == ProgramOperation::Div) {
                    return MakeNode(NotationKind::Fraction, std::move(*left), std::move(*right));
                }
                const Optional<NotationSign> sign = SignOf(node.operation);
                if (!sign) {
                    return std::nullopt;
                }
                const Binding binding = BindingOfSign(*sign);
                const Binding leftBinding = BindingOf(*left);
                const Binding rightBinding = BindingOf(*right);
                const bool chains = binding == Binding::Comparison;
                const bool leftParentheses = leftBinding < binding || (chains && leftBinding == binding);
                const bool rightParentheses = rightBinding < binding || (chains && rightBinding == binding) || StartsWithMinus(*right)  //
                                              || (*sign == NotationSign::Minus && rightBinding == Binding::Sum);
                return MakeNode(NotationKind::Row, Parenthesized(std::move(*left), leftParentheses), MakeSign(*sign), Parenthesized(std::move(*right), rightParentheses));
            }

            Optional<NotationNode> BuildCall(const ExprNode& node) const {
                const ExprFunction* function = FindExprFunction(node.text);
                if (function == nullptr || node.argumentCount != function->arity) {
                    return std::nullopt;
                }
                Vector<NotationNode> arguments;
                arguments.reserve(node.argumentCount);
                for (uint32_t i = 0; i < node.argumentCount; ++i) {
                    Optional<NotationNode> argument = Build(_ast.arguments[node.firstArgument + i]);
                    if (!argument) {
                        return std::nullopt;
                    }
                    arguments.push_back(std::move(*argument));
                }
                // The other shapes carry no operation of their own
                if (function->shape == ExprFunctionShape::SameType) {
                    switch (function->operation) {
                        case ProgramOperation::Pow:
                            return MakeNode(NotationKind::Power, PowerBase(std::move(arguments[0])), std::move(arguments[1]));
                        case ProgramOperation::Exp:
                            return MakeNode(NotationKind::Power, MakeLeaf(NotationKind::Symbol, "e"), std::move(arguments[0]));
                        case ProgramOperation::Sqrt:
                            return MakeNode(NotationKind::Root, std::move(arguments[0]));
                        case ProgramOperation::Abs:
                            return Fenced(NotationFence::Bars, std::move(arguments[0]));
                        case ProgramOperation::Floor:
                            return Fenced(NotationFence::Floor, std::move(arguments[0]));
                        case ProgramOperation::Ceil:
                            return Fenced(NotationFence::Ceiling, std::move(arguments[0]));
                        default:
                            break;
                    }
                }
                NotationNode call = MakeLeaf(NotationKind::Function, FunctionName(*function));
                if (function->shape == ExprFunctionShape::SameType && function->operation == ProgramOperation::Log10) {
                    call.subscript = "10";
                }
                call.children = std::move(arguments);
                return call;
            }

            const ExprAst& _ast;
            FunctionRef<NotationNode(StringView)> _name;
        };

        NotationNode UnitSymbolNode(const UnitFactor& factor) {
            NotationNode symbol = MakeLeaf(NotationKind::Word, {});
            if (factor.prefix == 'u') {
                symbol.text = "µ";
            } else if (factor.prefix != 0) {
                symbol.text.push_back(factor.prefix);
            }
            if (factor.symbol == "Ohm") {
                symbol.text += "Ω";
            } else if (factor.symbol == "deg") {
                symbol.text += "°";
            } else {
                symbol.text.append(factor.symbol.data(), factor.symbol.size());
            }
            if (factor.exponent == 1.0) {
                return symbol;
            }
            return MakeNode(NotationKind::Power, std::move(symbol), MakeNumber(Format("{}", factor.exponent)));
        }

        /// The factors of one side of the slash, a dot between them
        NotationNode ProductOfUnits(Vector<NotationNode> factors) {
            if (factors.size() == 1) {
                return std::move(factors.front());
            }
            Vector<NotationNode> children;
            for (NotationNode& factor : factors) {
                if (!children.empty()) {
                    children.push_back(MakeSign(NotationSign::Dot));
                }
                children.push_back(std::move(factor));
            }
            return MakeRow(std::move(children));
        }

    }  // namespace

    NotationNode MakeNumber(StringView text) {
        const size_t at = text.find_first_of("eE");
        if (at == StringView::npos) {
            return MakeLeaf(NotationKind::Number, text);
        }
        const StringView mantissa = text.substr(0, at);
        StringView digits = text.substr(at + 1);
        const bool negative = digits.starts_with('-');
        if (negative || digits.starts_with('+')) {
            digits.remove_prefix(1);
        }
        while (digits.size() > 1 && digits.front() == '0') {
            digits.remove_prefix(1);
        }
        String exponent(negative ? "-" : "");
        exponent.append(digits.data(), digits.size());
        NotationNode power = MakeNode(NotationKind::Power, MakeLeaf(NotationKind::Number, "10"), MakeLeaf(NotationKind::Number, exponent));
        if (mantissa == "1") {
            return power;
        }
        if (mantissa == "-1") {
            return MakeNode(NotationKind::Row, MakeSign(NotationSign::Negate), std::move(power));
        }
        return MakeNode(NotationKind::Row, MakeLeaf(NotationKind::Number, mantissa), MakeSign(NotationSign::Dot), std::move(power));
    }

    NotationNode MakeSign(NotationSign sign) {
        NotationNode node;
        node.kind = NotationKind::Sign;
        node.sign = sign;
        return node;
    }

    NotationNode MakeRow(Vector<NotationNode> children) {
        NotationNode node;
        node.children = std::move(children);
        return node;
    }

    bool StartsWithDegree(const NotationNode& unit) {
        if (unit.kind == NotationKind::Word) {
            return unit.text == "°";
        }
        return !unit.children.empty() && StartsWithDegree(unit.children.front());
    }

    Optional<NotationNode> MakeUnit(StringView text) {
        const auto factors = SplitUnit(text);
        if (!factors.has_value()) {
            return std::nullopt;
        }
        Vector<NotationNode> above;
        Vector<NotationNode> below;
        for (const UnitFactor& factor : *factors) {
            (factor.divides ? below : above).push_back(UnitSymbolNode(factor));
        }
        if (above.empty()) {
            return MakeRow({});
        }
        if (below.empty()) {
            return ProductOfUnits(std::move(above));
        }
        const bool several = below.size() > 1;
        return MakeNode(NotationKind::Row, ProductOfUnits(std::move(above)), MakeSign(NotationSign::Slash), Parenthesized(ProductOfUnits(std::move(below)), several));
    }

    Optional<NotationNode> MakeQuantity(StringView number, StringView unit) {
        if (unit.empty()) {
            return MakeNumber(number);
        }
        Optional<NotationNode> set = MakeUnit(unit);
        if (!set) {
            return std::nullopt;
        }
        return MakeNode(NotationKind::Quantity, MakeNumber(number), std::move(*set));
    }

    Optional<NotationNode> BuildNotation(const ExprAst& ast, FunctionRef<NotationNode(StringView)> name) {
        if (ast.nodes.empty()) {
            return std::nullopt;
        }
        return NotationBuilder(ast, name).Build(ast.root);
    }

}  // namespace BECore
