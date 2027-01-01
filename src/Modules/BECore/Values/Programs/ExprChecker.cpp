#include "ExprChecker.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Programs/Components.h>
#include <BECore/Values/Programs/ExprCheckerImpl.h>
#include <BECore/Values/Programs/ExprParser.h>
#include <BECore/Values/Programs/Kernels.h>
#include <cmath>

namespace BECore {

    namespace ExprImpl {

        Checker::Checker(const ExprAst& ast, CheckState& state, const ContextDecl& declaration, const CompileOptions& options)
            : _ast(ast), _declaration(declaration), _options(options), _state(state), _out(state.out) {
            // The children of a node come before it, so one pass in order sees the children's answers
            _hasName.resize(ast.nodes.size(), false);
            // A loop variable is read from the list, so a bare name that is one gives its operand a type as a path does (`c * 2` over a list of `int`). The variable comes after the
            // body in the node order, so the names are collected first; a bare name of the same text that is no variable counts too, which only makes it checked earlier
            ArenaVector<StringView> variables;
            for (const ExprNode& node : ast.nodes) {
                const ExprListFunction* function = node.kind == ExprNodeKind::Call ? FindListFunction(node.text) : nullptr;
                if (function != nullptr && function->isFold && node.argumentCount == function->arity && ast[ast.arguments[node.firstArgument + 1]].kind == ExprNodeKind::Name) {
                    variables.push_back(ast[ast.arguments[node.firstArgument + 1]].text);
                }
            }
            for (size_t i = 0; i < ast.nodes.size(); ++i) {
                const ExprNode& node = ast.nodes[i];
                switch (node.kind) {
                    case ExprNodeKind::Name:
                        // Any other bare name is a level, a function or an enumerator: only a path, a variable, a constant and a named formula give their operand a type to the others
                        _hasName[i] = node.text.find('.') != String::npos || std::find(variables.begin(), variables.end(), StringView(node.text)) != variables.end() ||
                                      FindConstant(node.text) != nullptr || FindFormula(node.text).has_value();
                        break;
                    case ExprNodeKind::Call:
                        // The type of a `ByLevel` is the one beside it, however its index is read, so it waits for the operands that have a type of their own
                        if (node.text == kNamedTableFunction) {
                            break;
                        }
                        for (uint32_t a = 0; a < node.argumentCount; ++a) {
                            _hasName[i] = _hasName[i] || _hasName[ast.arguments[node.firstArgument + a]];
                        }
                        break;
                    case ExprNodeKind::Unary:
                    case ExprNodeKind::Member:
                    case ExprNodeKind::Index:
                        _hasName[i] = _hasName[node.first];
                        break;
                    case ExprNodeKind::Binary:
                        _hasName[i] = _hasName[node.first] || _hasName[node.second];
                        break;
                    default:
                        break;
                }
            }
        }

        std::expected<TypedExpr, ProgramError> Checker::Run(const TypeDesc& expected) {
            const auto wanted = CheckExpectedType(expected);
            if (!wanted.has_value()) {
                return std::unexpected(wanted.error());
            }
            const ExprType want = *wanted;
            _state.astNodes = _ast.nodes.size();
            _out.nodes.reserve(_ast.nodes.size());
            const TypedResult root = Check(_ast.root, want);
            if (!root.has_value()) {
                return std::unexpected(root.error());
            }
            const TypedNode& node = _out.nodes[*root];
            if (node.type != want) {
                return Refuse(_ast[_ast.root].column, Format("the formula is {}, but a value of {} is asked for{}", Typed(node.type), DescribeExprType(want), ConvertHint(node.type, want)));
            }
            _out.root = *root;
            _out.type = want;
            ListSharedNodes();
            return std::move(_out);
        }

        std::expected<void, ProgramError> Checker::CheckWithoutType() {
            _state.astNodes = _ast.nodes.size();
            if (const TypedResult root = Check(_ast.root, std::nullopt); !root.has_value()) {
                return std::unexpected(root.error());
            }
            return {};
        }

        std::unexpected<ProgramError> Checker::RefuseChain(uint32_t column, String message) {
            _state.chainError = true;
            return Refuse(column, std::move(message));
        }

        std::unexpected<ProgramError> Checker::TooDeep(uint32_t column) {
            return RefuseChain(column, Format("the formula and the named formulas it reads go more than {} levels deep: shorten the chain of names", kMaxCheckDepth));
        }

        TypedNodeId Checker::Emit(TypedNode node) {
            _out.nodes.push_back(std::move(node));
            return static_cast<TypedNodeId>(_out.nodes.size() - 1);
        }

        TypedNodeId Checker::EmitOperation(Opcode opcode, const ExprType& type, uint32_t column, std::initializer_list<TypedNodeId> operands) {
            TypedNode node;
            node.kind = TypedNodeKind::Operation;
            node.type = type;
            node.opcode = opcode;
            node.column = column;
            for (const TypedNodeId operand : operands) {
                node.operands[node.operandCount++] = operand;
            }
            return Emit(std::move(node));
        }

        const ExprType& Checker::TypeOf(TypedNodeId id) const {
            return _out.nodes[id].type;
        }

        TypedResult Checker::Check(ExprNodeId id, Optional<ExprType> hint) {
            const ExprNode& node = _ast[id];
            const Descent level(_state.depth);
            if (_state.depth > kMaxCheckDepth) {
                return TooDeep(node.column);
            }
            switch (node.kind) {
                case ExprNodeKind::Number:
                    return CheckLiteral(id, hint);
                case ExprNodeKind::Bool: {
                    TypedNode constant;
                    constant.type = ProgramType::Bool;
                    constant.constant = ImageOf<bool>(node.boolValue);
                    constant.column = node.column;
                    return Emit(std::move(constant));
                }
                case ExprNodeKind::String: {
                    TypedNode constant;
                    constant.type = ProgramType::String;
                    constant.constant = ImageOf<PoolString>(PoolString::Intern(node.text));
                    constant.column = node.column;
                    return Emit(std::move(constant));
                }
                case ExprNodeKind::Name:
                    return CheckName(id, hint);
                case ExprNodeKind::Call:
                    return CheckCall(id, hint);
                case ExprNodeKind::Member:
                    return AsValue(id, ResolveMember(id));
                case ExprNodeKind::Unary:
                    return CheckUnary(id, hint);
                case ExprNodeKind::Binary:
                    return CheckBinary(id, hint);
                case ExprNodeKind::Index:
                    return AsValue(id, CheckIndex(id));
            }
            return Refuse(node.column, "unknown node");
        }

        bool Checker::IsLiteral(ExprNodeId id) const {
            const ExprNode& node = _ast[id];
            if (node.kind == ExprNodeKind::Number) {
                return true;
            }
            return node.kind == ExprNodeKind::Unary && node.operation == ProgramOperation::Neg && IsLiteral(node.first);
        }

        bool Checker::IsUntypedNumber(ExprNodeId id) const {
            const ExprNode& node = _ast[id];
            switch (node.kind) {
                case ExprNodeKind::Number:
                    return true;
                case ExprNodeKind::Unary:
                    return node.operation == ProgramOperation::Neg && IsUntypedNumber(node.first);
                case ExprNodeKind::Binary:
                    return IsArithmetic(node.operation) && IsUntypedNumber(node.first) && IsUntypedNumber(node.second);
                default:
                    return false;
            }
        }

        bool Checker::ContainsFloatLiteral(ExprNodeId id) const {
            const ExprNode& node = _ast[id];
            switch (node.kind) {
                case ExprNodeKind::Number:
                    return node.isFloat;
                case ExprNodeKind::Call:
                    for (uint32_t i = 0; i < node.argumentCount; ++i) {
                        if (ContainsFloatLiteral(_ast.arguments[node.firstArgument + i])) {
                            return true;
                        }
                    }
                    return false;
                case ExprNodeKind::Unary:
                case ExprNodeKind::Member:
                    return ContainsFloatLiteral(node.first);
                case ExprNodeKind::Binary:
                    return ContainsFloatLiteral(node.first) || ContainsFloatLiteral(node.second);
                default:
                    return false;
            }
        }

        TypedResult Checker::CheckLiteral(ExprNodeId id, Optional<ExprType> hint) {
            bool negative = false;
            ExprNodeId number = id;
            while (_ast[number].kind == ExprNodeKind::Unary) {
                negative = !negative;
                number = _ast[number].first;
            }
            const ExprNode& node = _ast[number];
            const uint32_t column = _ast[id].column;
            const bool numberHint = hint.has_value() && IsNumberType(hint->program);

            TypedNode constant;
            constant.column = column;
            if (node.isFloat) {
                const Optional<double> parsed = StringUtils::ParseNumber<double>(node.text);
                if (!parsed.has_value() || !std::isfinite(*parsed)) {
                    return Refuse(column, Format("the number '{}' is out of the range of a double", node.text));
                }
                const double value = negative ? -*parsed : *parsed;
                const ProgramType type = numberHint ? hint->program : ProgramType::Float;
                constant.type = type;
                if (type == ProgramType::Double) {
                    constant.constant = ImageOf<double>(value);
                } else if (type == ProgramType::Float) {
                    if (std::abs(value) > static_cast<double>(std::numeric_limits<float>::max())) {
                        return Refuse(column, Format("the number '{}' is out of the range of a float; use a double", node.text));
                    }
                    // The text is read as a float itself: through a double the value would be rounded twice. What is below the smallest float is still the nearest one (0 or a subnormal)
                    const Optional<float> single = StringUtils::ParseNumber<float>(node.text);
                    const float rounded = single.has_value() ? *single : static_cast<float>(std::abs(value));
                    constant.constant = ImageOf<float>(negative ? -rounded : rounded);
                } else {
                    return Refuse(column, Format("the number '{}' is a float literal, but {} is needed here; write an integer, or convert the other side with float(x)", node.text, Typed(type)));
                }
                return Emit(std::move(constant));
            }

            const Optional<uint64_t> magnitude = StringUtils::ParseNumber<uint64_t>(node.text);
            if (!magnitude.has_value()) {
                return Refuse(column, Format("the integer '{}' does not fit an int64", node.text));
            }
            ProgramType type = ProgramType::Int32;
            if (numberHint) {
                type = hint->program;
            } else if (*magnitude > (negative ? kInt32MagnitudeLimit : kInt32MagnitudeLimit - 1)) {
                type = ProgramType::Int64;
            }
            constant.type = type;
            const auto signedValue = [&]() { return negative ? static_cast<int64_t>(uint64_t{0} - *magnitude) : static_cast<int64_t>(*magnitude); };
            switch (type) {
                case ProgramType::Int32:
                    if (*magnitude > (negative ? kInt32MagnitudeLimit : kInt32MagnitudeLimit - 1)) {
                        return Refuse(column, Format("the integer '{}' does not fit an int; write it as an int64 value or a float", node.text));
                    }
                    constant.constant = ImageOf<int32_t>(static_cast<int32_t>(signedValue()));
                    break;
                case ProgramType::Int64:
                    if (*magnitude > (negative ? kInt64MagnitudeLimit : kInt64MagnitudeLimit - 1)) {
                        return Refuse(column, Format("the integer '{}' does not fit an int64", node.text));
                    }
                    constant.constant = ImageOf<int64_t>(signedValue());
                    break;
                case ProgramType::Float:
                    constant.constant = ImageOf<float>(negative ? -static_cast<float>(*magnitude) : static_cast<float>(*magnitude));
                    break;
                case ProgramType::Double:
                    constant.constant = ImageOf<double>(negative ? -static_cast<double>(*magnitude) : static_cast<double>(*magnitude));
                    break;
                default:
                    return Refuse(column, Format("a number is no {}", ProgramTypeName(type)));
            }
            return Emit(std::move(constant));
        }

        bool Checker::LiteralIsZero(ExprNodeId id) const {
            ExprNodeId number = id;
            while (_ast[number].kind == ExprNodeKind::Unary) {
                number = _ast[number].first;
            }
            const ExprNode& node = _ast[number];
            if (node.isFloat) {
                const Optional<double> value = StringUtils::ParseNumber<double>(node.text);
                return value.has_value() && *value == 0.0;
            }
            const Optional<uint64_t> value = StringUtils::ParseNumber<uint64_t>(node.text);
            return value.has_value() && *value == 0;
        }

        TypedResult Checker::CheckName(ExprNodeId id, Optional<ExprType> hint) {
            return AsValue(id, ResolveName(id, hint));
        }

        ReferenceResult Checker::ResolveName(ExprNodeId id, Optional<ExprType> hint) {
            const ExprNode& node = _ast[id];
            const StringView text = node.text;
            const size_t dot = text.find('.');
            const StringView members = dot == StringView::npos ? StringView() : text.substr(dot + 1);
            if (const LoopScope* scope = FindScope(text.substr(0, dot))) {
                return ResolveVariable(node, *scope, members);
            }
            if (const CompileConstant* constant = FindConstant(text.substr(0, dot))) {
                return ResolveConstant(*constant, members, node.column);
            }
            if (const Optional<size_t> formula = FindFormula(text.substr(0, dot))) {
                return ResolveFormula(*formula, members, node.column);
            }
            if (dot == StringView::npos) {
                return Wrap(CheckBareName(node, hint));
            }
            const TypeDesc* field = FieldDescriptor(text);
            if (field == nullptr) {
                if (const Optional<TypedResult> component = CheckComponentPath(node)) {
                    return Wrap(*component);
                }
                // The refusal of a path that names no fixed field does not depend on the type asked for
                const auto refused = LinkSlot(_declaration, text, DescribeType<int32_t>());
                return Refuse(node.column, refused.has_value() ? FieldOfAnotherType(text, nullptr) : refused.error().message);
            }
            if (field->kind == TypeKind::List) {
                const auto list = LinkList(_declaration, text);
                if (!list.has_value()) {
                    return Refuse(node.column, list.error().message);
                }
                return EmitList(text, *list->list, list->offset, SlotRef{list->level, list->offset}, std::nullopt, node.column);
            }
            const Optional<ExprType> type = ProgramTypeFor(*field);
            if (!type.has_value()) {
                return Refuse(node.column, FieldOfAnotherType(text, field));
            }
            const auto slot = LinkSlot(_declaration, text, *field);
            if (!slot.has_value()) {
                return Refuse(node.column, slot.error().message);
            }
            return Reference{EmitSlot(node.text, *type, *slot, node.column)};
        }

        ReferenceResult Checker::Wrap(const TypedResult& result) {
            if (!result.has_value()) {
                return std::unexpected(result.error());
            }
            return Reference{*result};
        }

        const LoopScope* Checker::FindScope(StringView name) const {
            for (const LoopScope& scope : _scopes) {
                if (scope.name == name) {
                    return &scope;
                }
            }
            return nullptr;
        }

        String Checker::Describe(ExprNodeId id) const {
            const ExprNode& node = _ast[id];
            switch (node.kind) {
                case ExprNodeKind::Name:
                case ExprNodeKind::Number:
                    return String(node.text.data(), node.text.size());
                case ExprNodeKind::Member:
                    return Format("{}.{}", Describe(node.first), node.text);
                case ExprNodeKind::Index: {
                    const ExprNodeKind kind = _ast[node.second].kind;
                    const bool simple = kind == ExprNodeKind::Name || kind == ExprNodeKind::Number;
                    return Format("{}[{}]", Describe(node.first), simple ? Describe(node.second) : String("..."));
                }
                case ExprNodeKind::Call:
                    return Format("{}(...)", node.text);
                default:
                    return "the expression";
            }
        }

        String Checker::DescribeElements(const Reference& list) {
            return list.element != nullptr ? String(list.element->Name()) : DescribeDescriptor(*list.list->element);
        }

        TypedResult Checker::AsValue(ExprNodeId id, const ReferenceResult& reference) {
            if (!reference.has_value()) {
                return std::unexpected(reference.error());
            }
            const TypedNode& node = _out.nodes[reference->id];
            const String text = Describe(id);
            if (node.kind == TypedNodeKind::List) {
                return Refuse(_ast[id].column, Format("'{}' is a list of {}, not a value: size({}) is its length, {}[i] its element i, and count, any, all, sum, min and max over it give values", text,
                                                      DescribeElements(*reference), text, text));
            }
            if (node.kind == TypedNodeKind::Element) {
                return Refuse(_ast[id].column, Format("'{}' is {}, an element of a list, not a value: read a field of it, for example {}.{}", text, DescribeElements(*reference), text,
                                                      FirstFieldName(*reference->element)));
            }
            return reference->id;
        }

        String Checker::FirstFieldName(const TypeInfo& type) {
            const Vector<FieldRef> fields = TypeRegistry::GetInstance().AllFields(type);
            return fields.empty() ? String("field") : String(fields.front().field->name);
        }

        TypedNodeId Checker::EmitSlot(StringView path, const ExprType& type, SlotRef slot, uint32_t column) {
            TypedNode typed;
            typed.kind = TypedNodeKind::Slot;
            typed.type = type;
            typed.slot = slot;
            typed.path.assign(path.data(), path.size());
            typed.column = column;
            return Emit(std::move(typed));
        }

        const CompileConstant* Checker::FindConstant(StringView name) const {
            const auto found = std::find_if(_options.constants.begin(), _options.constants.end(), [name](const CompileConstant& constant) { return constant.name == name; });
            return found == _options.constants.end() ? nullptr : &*found;
        }

        ReferenceResult Checker::ResolveConstant(const CompileConstant& constant, StringView members, uint32_t column) {
            if (!members.empty()) {
                const auto component = ComponentIndex(ProgramType::Double, members.substr(0, members.find('.')), column);
                return std::unexpected(component.error());
            }
            TypedNode typed;
            typed.type = ProgramType::Double;
            typed.constant = ImageOf<double>(constant.value);
            typed.column = column;
            return Reference{Emit(std::move(typed))};
        }

        Optional<size_t> Checker::FindFormula(StringView name) const {
            const NamedFormula* found = _options.formulas != nullptr ? _options.formulas->Find(name) : nullptr;
            if (found == nullptr) {
                return std::nullopt;
            }
            return static_cast<size_t>(found - _options.formulas->Entries().data());
        }

        Vector<String> Checker::FormulaNames() const {
            Vector<String> names;
            if (_options.formulas != nullptr) {
                for (const NamedFormula& formula : _options.formulas->Entries()) {
                    names.push_back(formula.name);
                }
            }
            return names;
        }

        ReferenceResult Checker::ResolveFormula(size_t index, StringView members, uint32_t column) {
            const TypedResult value = ReadFormula(index, column);
            if (!value.has_value()) {
                return std::unexpected(value.error());
            }
            TypedNodeId current = *value;
            while (!members.empty()) {
                const size_t dot = members.find('.');
                const ExprType type = TypeOf(current);
                const auto component = ComponentIndex(type, members.substr(0, dot), column);
                if (!component.has_value()) {
                    return std::unexpected(component.error());
                }
                current = EmitExtract(current, type, *component, column);
                members = dot == StringView::npos ? StringView() : members.substr(dot + 1);
            }
            return Reference{current};
        }

        TypedResult Checker::ReadFormula(size_t index, uint32_t column) {
            const NamedFormula& formula = _options.formulas->Entries()[index];
            FormulaUse& use = _state.formulas[index];
            ++use.references;
            use.readInLoop = use.readInLoop || !_scopes.empty();
            if (use.node.has_value()) {
                return *use.node;
            }
            if (const auto first = std::find(_state.chain.begin(), _state.chain.end(), index); first != _state.chain.end()) {
                String cycle;
                for (auto link = first; link != _state.chain.end(); ++link) {
                    cycle += _options.formulas->Entries()[*link].name;
                    cycle += " -> ";
                }
                return RefuseChain(column, Format("the named formulas make a cycle: {}{}", cycle, formula.name));
            }
            if (const String problem = ReservedNameProblem(formula.name); !problem.empty()) {
                return Refuse(column, Format("named formula '{}' needs another name: {}", formula.name, problem));
            }
            const size_t firstNode = _out.nodes.size();
            _state.chain.push_back(index);
            const TypedResult value = CheckFormulaText(formula.expr);
            _state.chain.pop_back();
            if (!value.has_value()) {
                ProgramError error = value.error();
                if (!_state.chainError) {
                    error.message = Format("named formula '{}', column {}: {}", formula.name, error.column, error.message);
                }
                error.column = column;
                return std::unexpected(std::move(error));
            }
            // The columns of the nodes are bytes of the formula's text; what a later pass refuses is shown at the reference, in the text that was given
            for (size_t i = firstNode; i < _out.nodes.size(); ++i) {
                _out.nodes[i].column = column;
            }
            use.node = *value;
            return *value;
        }

        TypedResult Checker::CheckFormulaText(StringView text) {
            const auto ast = ParseExpression(text);
            if (!ast.has_value()) {
                return std::unexpected(ast.error());
            }
            _state.astNodes += ast->nodes.size();
            if (_state.astNodes > ExprLimits::kMaxNodes) {
                return RefuseChain(0, Format("the formula and the named formulas it reads have more than {} parts", ExprLimits::kMaxNodes));
            }
            Checker nested(*ast, _state, _declaration, _options);
            return nested.Check(ast->root, std::nullopt);
        }

        void Checker::ListSharedNodes() {
            for (const FormulaUse& use : _state.formulas) {
                if (use.node.has_value() && (use.references > 1 || use.readInLoop)) {
                    _out.sharedNodes.push_back(*use.node);
                }
            }
            std::sort(_out.sharedNodes.begin(), _out.sharedNodes.end());
        }

        std::expected<uint32_t, ProgramError> Checker::ComponentIndex(const ExprType& type, StringView name, uint32_t column) const {
            const ComponentSet set = ComponentsOf(type.program);
            if (set.count == 0) {
                return Refuse(column, Format("'.{}': {} has no components; only {} have them", name, Typed(type), TypesWithComponents()));
            }
            const Optional<uint32_t> index = set.Find(name);
            if (!index.has_value()) {
                return Refuse(column, Format("'.{}' is not a component of {}; it has {}", name, DescribeExprType(type), JoinComponentNames(set)));
            }
            return *index;
        }

        TypedNodeId Checker::EmitExtract(TypedNodeId base, const ExprType& type, uint32_t index, uint32_t column) {
            const TypedNodeId id = EmitOperation(OpcodeOf(ProgramOperation::Extract, type.program), ComponentsOf(type.program).type, column, {base});
            _out.nodes[id].immediate = index;
            return id;
        }

        ReferenceResult Checker::ResolveMember(ExprNodeId id) {
            ArenaVector<const ExprNode*> members;
            ExprNodeId bottom = id;
            while (_ast[bottom].kind == ExprNodeKind::Member) {
                members.push_back(&_ast[bottom]);
                bottom = _ast[bottom].first;
            }
            std::reverse(members.begin(), members.end());
            const ReferenceResult base = CheckReference(bottom);
            if (!base.has_value()) {
                return base;
            }
            if (_out.nodes[base->id].kind == TypedNodeKind::Element) {
                ArenaString path;
                for (const ExprNode* member : members) {
                    path += path.empty() ? "" : ".";
                    path.append(member->text.data(), member->text.size());
                }
                return ResolveInElement(*base, path, members.front()->column, Describe(id));
            }
            const TypedResult value = AsValue(bottom, base);
            if (!value.has_value()) {
                return std::unexpected(value.error());
            }
            TypedNodeId current = *value;
            for (const ExprNode* member : members) {
                const ExprType type = TypeOf(current);
                const auto index = ComponentIndex(type, member->text, member->column);
                if (!index.has_value()) {
                    return std::unexpected(index.error());
                }
                current = EmitExtract(current, type, *index, member->column);
            }
            return Reference{current};
        }

        ReferenceResult Checker::CheckReference(ExprNodeId id) {
            switch (_ast[id].kind) {
                case ExprNodeKind::Name:
                    return ResolveName(id, std::nullopt);
                case ExprNodeKind::Member:
                case ExprNodeKind::Index: {
                    // These two recurse here without passing through `Check`, which counts the levels of every other node
                    const Descent level(_state.depth);
                    if (_state.depth > kMaxCheckDepth) {
                        return TooDeep(_ast[id].column);
                    }
                    return _ast[id].kind == ExprNodeKind::Member ? ResolveMember(id) : CheckIndex(id);
                }
                default:
                    return Wrap(Check(id, std::nullopt));
            }
        }

        Optional<TypedResult> Checker::CheckComponentPath(const ExprNode& node) {
            const StringView text = node.text;
            const size_t last = text.rfind('.');
            if (last == text.find('.')) {
                return std::nullopt;
            }
            const StringView prefix = text.substr(0, last);
            const StringView name = text.substr(last + 1);
            const TypeDesc* field = FieldDescriptor(prefix);
            const Optional<ExprType> type = field != nullptr ? ProgramTypeFor(*field) : std::nullopt;
            if (!type.has_value()) {
                return std::nullopt;
            }
            const auto index = ComponentIndex(*type, name, node.column);
            if (!index.has_value()) {
                return TypedResult(std::unexpected(index.error()));
            }
            const ComponentSet set = ComponentsOf(type->program);
            const auto slot = LinkSlot(_declaration, prefix, *field);
            if (!slot.has_value()) {
                return Refuse(node.column, slot.error().message);
            }
            if (set.stride != ProgramTypeSize(set.type)) {
                return EmitExtract(EmitSlot(prefix, *type, *slot, node.column), *type, *index, node.column);
            }
            const uint64_t offset = uint64_t{slot->offset} + set.Offset(*index);
            if (offset > std::numeric_limits<uint32_t>::max()) {
                return Refuse(node.column, Format("path '{}': the field is {} bytes into its level, more than a slot can address", text, offset));
            }
            return EmitSlot(text, ExprType(set.type), SlotRef{slot->level, static_cast<uint32_t>(offset)}, node.column);
        }

        const TypeDesc* Checker::FieldDescriptor(StringView path) const {
            const size_t dot = path.find('.');
            const Optional<LevelIndex> level = _declaration.IndexOf(path.substr(0, dot));
            if (!level.has_value()) {
                return nullptr;
            }
            const auto compiled = CompilePath(*_declaration.Levels()[*level].type, path.substr(dot + 1));
            return compiled.has_value() && compiled->IsFixed() ? compiled->type : nullptr;
        }

        String Checker::FieldOfAnotherType(StringView path, const TypeDesc* field) const {
            const String fieldType = field != nullptr ? Format("of the type {}", DescribeDescriptor(*field)) : String("of another type");
            return Format("path '{}': the field is {}, and a formula reads only fields of the types {}", path, fieldType, ListFormulaTypes());
        }

        TypedResult Checker::CheckBareName(const ExprNode& node, Optional<ExprType> hint) {
            const StringView name = node.text;
            if (_declaration.IndexOf(name).has_value()) {
                // LinkSlot says what a bare level is
                const auto slot = LinkSlot(_declaration, name, DescribeType<int32_t>());
                return Refuse(node.column, slot.has_value() ? Format("'{}' is a level, a path names a field of it ({}.field)", name, name) : slot.error().message);
            }
            if (FindExprFunction(name) != nullptr || FindListFunction(name) != nullptr || name == kTableFunction || name == kNamedTableFunction || !ProgramDomain::FindOperations(name).empty()) {
                return Refuse(node.column, Format("'{}' is a function: call it as {}(...)", name, name));
            }
            if (hint.has_value() && hint->program == ProgramType::Enum && hint->enumeration != nullptr) {
                return CheckEnumerator(node, *hint);
            }
            if (ProgramDomain::FindType(name).has_value()) {
                return Refuse(node.column, Format("'{}' is a type, not a value: a value of it is a field, read by a path (level.field)", name));
            }
            Vector<String> known;
            for (const ContextLevel& level : _declaration.Levels()) {
                known.push_back(level.name);
            }
            const String levels = StringUtils::Join(known, ", ");
            const Vector<String> formulaNames = FormulaNames();
            known.insert(known.end(), formulaNames.begin(), formulaNames.end());
            const String formulas = formulaNames.empty() ? String() : Format("; the named formulas are: {}", StringUtils::Join(formulaNames, ", "));
            const Vector<String> functionNames = FunctionNames();
            known.insert(known.end(), functionNames.begin(), functionNames.end());
            const String functions = StringUtils::Join(functionNames, ", ");
            const String hintText = IDeserializer::MakeDidYouMeanHint(name, {&known});
            return Refuse(node.column, Format("unknown name '{}'{}; the declared levels are: {}{}; the functions are: {}; an enumerator is a name too, but it needs an enum beside it", name, hintText,
                                              levels.empty() ? String("none") : levels, formulas, functions));
        }

        TypedResult Checker::CheckEnumerator(const ExprNode& node, const ExprType& type) {
            const TypeDesc& enumeration = *type.enumeration;
            for (size_t i = 0; i < enumeration.names.size(); ++i) {
                if (enumeration.names[i] == node.text) {
                    TypedNode constant;
                    constant.type = type;
                    constant.constant = ImageOf<ProgramEnum>(ProgramEnum{static_cast<uint32_t>(i)});
                    constant.column = node.column;
                    return Emit(std::move(constant));
                }
            }
            Vector<String> known;
            for (const auto& enumerator : enumeration.names) {
                known.push_back(String(enumerator));
            }
            for (const ContextLevel& level : _declaration.Levels()) {
                known.push_back(level.name);
            }
            const Vector<String> formulaNames = FormulaNames();
            known.insert(known.end(), formulaNames.begin(), formulaNames.end());
            const String hintText = IDeserializer::MakeDidYouMeanHint(node.text, {&known});
            return Refuse(node.column, Format("unknown name '{}'{}; it is no level and no enumerator of {}", node.text, hintText, DescribeExprType(type)));
        }

        ExprType Checker::BesideHint(const ExprType& common, bool scalarBesideVector) {
            if (scalarBesideVector) {
                if (const Optional<ProgramType> scalar = ScalarOfVector(common.program)) {
                    return ExprType(*scalar);
                }
            }
            return common;
        }

        std::expected<ArenaVector<TypedNodeId>, ProgramError> Checker::CheckOperands(const ArenaVector<ExprNodeId>& operands, Optional<ExprType> hint, bool scalarBesideVector) {
            constexpr int kPasses = 3;
            ArenaVector<TypedNodeId> typed(operands.size(), 0);
            Optional<ExprType> common;
            Optional<ExprType> anchor = hint;
            bool allConstant = true;
            for (const ExprNodeId operand : operands) {
                allConstant = allConstant && !_hasName[operand];
            }
            if (allConstant && !(hint.has_value() && IsNumberType(hint->program))) {
                for (const ExprNodeId operand : operands) {
                    if (ContainsFloatLiteral(operand)) {
                        anchor = ProgramType::Float;
                    }
                }
            }
            for (int pass = 0; pass < kPasses; ++pass) {
                for (size_t i = 0; i < operands.size(); ++i) {
                    const int own = _hasName[operands[i]] ? 0 : (IsUntypedNumber(operands[i]) ? 2 : 1);
                    if (own != pass) {
                        continue;
                    }
                    const TypedResult result = Check(operands[i], common.has_value() ? Optional<ExprType>(BesideHint(*common, scalarBesideVector)) : anchor);
                    if (!result.has_value()) {
                        return std::unexpected(result.error());
                    }
                    typed[i] = *result;
                    if (!common.has_value()) {
                        common = TypeOf(*result);
                    }
                }
            }
            return typed;
        }

        std::expected<void, ProgramError> Checker::RequireSameType(const ArenaVector<ExprNodeId>& operands, const ArenaVector<TypedNodeId>& typed, const String& subject) const {
            for (size_t i = 1; i < operands.size(); ++i) {
                if (TypeOf(typed[i]) != TypeOf(typed[0])) {
                    return Refuse(_ast[operands[i]].column, Format("{} needs operands of one type, but they are {} and {}: there is no implicit conversion between types{}", subject,
                                                                   DescribeExprType(TypeOf(typed[0])), DescribeExprType(TypeOf(typed[i])), ConvertHint(TypeOf(typed[i]), TypeOf(typed[0]))));
                }
            }
            return {};
        }

        std::expected<ArenaVector<TypedNodeId>, ProgramError> Checker::CheckSameType(const ArenaVector<ExprNodeId>& operands, Optional<ExprType> hint, const String& subject) {
            auto typed = CheckOperands(operands, hint, false);
            if (!typed.has_value()) {
                return typed;
            }
            if (const auto same = RequireSameType(operands, *typed, subject); !same.has_value()) {
                return std::unexpected(same.error());
            }
            return typed;
        }

        std::unexpected<ProgramError> Checker::NotDefined(uint32_t column, const String& subject, ProgramOperation operation, const ExprType& type) const {
            if (type.program == ProgramType::Domain && type.domain != kNoDomainType) {
                return Refuse(column, Format("{} is not defined for {}; a value of {} has: {}", subject, DescribeExprType(type), DescribeExprType(type), DomainTypeHas(type.domain)));
            }
            return Refuse(column, Format("{} is not defined for {}; it works on {}{}", subject, DescribeExprType(type), TypesWith(operation), MixedPairsOf(operation)));
        }

        std::expected<void, ProgramError> Checker::RequireEquality(uint32_t column, const String& subject, const ExprType& type) const {
            if (type.program == ProgramType::Domain && type.domain != kNoDomainType && ProgramDomain::Type(type.domain).equality == DomainEquality::None) {
                return Refuse(column, Format("{} is not defined for {}: its values are not compared by their bytes (a float member or padding); a value of it has: {}", subject, DescribeExprType(type),
                                             DomainTypeHas(type.domain)));
            }
            return {};
        }

        TypedResult Checker::CheckUnary(ExprNodeId id, Optional<ExprType> hint) {
            const ExprNode& node = _ast[id];
            if (node.operation == ProgramOperation::Neg && IsLiteral(id)) {
                return CheckLiteral(id, hint);
            }
            const String subject = Format("the operator '{}'", OperatorSymbol(node.operation));
            if (node.operation == ProgramOperation::Not) {
                const TypedResult operand = Check(node.first, ProgramType::Bool);
                if (!operand.has_value()) {
                    return operand;
                }
                if (TypeOf(*operand) != ProgramType::Bool) {
                    return Refuse(_ast[node.first].column, Format("{} needs a bool, but the operand is {}; compare it, for example with != 0", subject, Typed(TypeOf(*operand))));
                }
                return EmitOperation(OpcodeOf(ProgramOperation::Not, ProgramType::Bool), ProgramType::Bool, node.column, {*operand});
            }
            const TypedResult operand = Check(node.first, hint);
            if (!operand.has_value()) {
                return operand;
            }
            const Opcode opcode = OpcodeOf(ProgramOperation::Neg, TypeOf(*operand).program);
            if (opcode == Opcode::Invalid) {
                return NotDefined(node.column, subject, ProgramOperation::Neg, TypeOf(*operand));
            }
            return EmitOperation(opcode, TypeOf(*operand), node.column, {*operand});
        }

        TypedResult Checker::CheckBinary(ExprNodeId id, Optional<ExprType> hint) {
            const ExprNode& node = _ast[id];
            const ProgramOperation operation = node.operation;
            const String subject = Format("the operator '{}'", OperatorSymbol(operation));
            if (IsLogic(operation)) {
                TypedNodeId operands[2] = {};
                const ExprNodeId sources[2] = {node.first, node.second};
                for (size_t i = 0; i < 2; ++i) {
                    const TypedResult operand = Check(sources[i], ProgramType::Bool);
                    if (!operand.has_value()) {
                        return operand;
                    }
                    if (TypeOf(*operand) != ProgramType::Bool) {
                        return Refuse(_ast[sources[i]].column,
                                      Format("{} needs bool operands, but the {} one is {}; compare it, for example with != 0", subject, i == 0 ? "left" : "right", Typed(TypeOf(*operand))));
                    }
                    operands[i] = *operand;
                }
                return EmitOperation(OpcodeOf(operation, ProgramType::Bool), ProgramType::Bool, node.column, {operands[0], operands[1]});
            }
            if ((operation == ProgramOperation::Div || operation == ProgramOperation::Mod) && IsLiteral(node.second) && LiteralIsZero(node.second)) {
                return Refuse(_ast[node.second].column, Format("{} by a literal zero", operation == ProgramOperation::Div ? "division" : "modulo"));
            }
            if (IsArithmetic(operation)) {
                return CheckArithmetic(node, hint, subject);
            }
            const auto operands = CheckSameType({node.first, node.second}, IsComparison(operation) ? Optional<ExprType>{} : hint, subject);
            if (!operands.has_value()) {
                return std::unexpected(operands.error());
            }
            const ExprType common = TypeOf((*operands)[0]);
            if (operation == ProgramOperation::Eq || operation == ProgramOperation::Ne) {
                if (const auto equality = RequireEquality(node.column, subject, common); !equality.has_value()) {
                    return std::unexpected(equality.error());
                }
            }
            const Opcode opcode = OpcodeOf(operation, common.program);
            if (opcode == Opcode::Invalid) {
                return NotDefined(node.column, subject, operation, common);
            }
            return EmitOperation(opcode, IsComparison(operation) ? ProgramType::Bool : common, node.column, {(*operands)[0], (*operands)[1]});
        }

        TypedResult Checker::CheckArithmetic(const ExprNode& node, Optional<ExprType> hint, const String& subject) {
            const ProgramOperation operation = node.operation;
            const ArenaVector<ExprNodeId> sources{node.first, node.second};
            const auto operands = CheckOperands(sources, hint, operation == ProgramOperation::Mul || operation == ProgramOperation::Div);
            if (!operands.has_value()) {
                return std::unexpected(operands.error());
            }
            const ExprType left = TypeOf((*operands)[0]);
            const ExprType right = TypeOf((*operands)[1]);
            if (left == right) {
                const Opcode opcode = OpcodeOf(operation, left.program);
                if (opcode == Opcode::Invalid) {
                    return NotDefined(node.column, subject, operation, left);
                }
                return EmitOperation(opcode, left, node.column, {(*operands)[0], (*operands)[1]});
            }
            const Opcode mixed = left.program != right.program ? MixedOpcodeOf(operation, left.program, right.program) : Opcode::Invalid;
            if (mixed != Opcode::Invalid) {
                return EmitOperation(mixed, ExprType(*ResultTypeOf(mixed)), node.column, {(*operands)[0], (*operands)[1]});
            }
            if (!TakesPartIn(operation, left.program)) {
                return NotDefined(node.column, subject, operation, left);
            }
            return Refuse(_ast[node.second].column, Format("{} needs operands of one type, but they are {} and {}: there is no implicit conversion between types{}{}", subject, DescribeExprType(left),
                                                           DescribeExprType(right), ConvertHint(right, left), MixedPairsOf(operation)));
        }

        TypedResult Checker::CheckCall(ExprNodeId id, Optional<ExprType> hint) {
            const ExprNode& node = _ast[id];
            if (node.text == kTableFunction) {
                return CheckTable(node, hint);
            }
            if (node.text == kNamedTableFunction) {
                return CheckNamedTable(node, hint);
            }
            const ExprFunction* function = FindExprFunction(node.text);
            const ExprListFunction* listFunction = FindListFunction(node.text);
            // `min` and `max` are in both tables: three arguments are a fold, any other count is the row of the numbers and its arity error. A game's operation may
            // share the name of a list function (`any` of a mask): a count that one of its overloads takes is the operation's, any other the list function's arity error
            if (listFunction != nullptr && function == nullptr && node.argumentCount != listFunction->arity) {
                const Vector<DomainOperationId> operations = ProgramDomain::FindOperations(node.text);
                const bool countFits = std::any_of(operations.begin(), operations.end(), [&node](DomainOperationId id) { return ProgramDomain::Operation(id).parameterCount == node.argumentCount; });
                if (countFits) {
                    return CheckDomainCall(node, operations);
                }
            }
            if (listFunction != nullptr && (function == nullptr || node.argumentCount == listFunction->arity)) {
                return CheckListFunction(node, *listFunction, hint);
            }
            if (function == nullptr) {
                if (_declaration.IndexOf(node.text).has_value()) {
                    return Refuse(node.column, Format("'{}' is a level, not a function", node.text));
                }
                if (const Vector<DomainOperationId> operations = ProgramDomain::FindOperations(node.text); !operations.empty()) {
                    return CheckDomainCall(node, operations);
                }
                if (ProgramDomain::FindType(node.text).has_value()) {
                    return Refuse(node.column, Format("'{}' is a type, not a function; a value of it is a field, read by a path (level.field)", node.text));
                }
                if (FindFormula(node.text).has_value()) {
                    return Refuse(node.column, Format("'{}' is a named formula, not a function: read it by its name alone", node.text));
                }
                return Refuse(node.column, Format("unknown function '{}'; the functions are: {}", node.text, StringUtils::Join(FunctionNames(), ", ")));
            }
            if (node.argumentCount != function->arity) {
                return Refuse(node.column, ArityMessage(node, function->arity));
            }
            ArenaVector<ExprNodeId> arguments;
            arguments.reserve(node.argumentCount);
            for (uint32_t i = 0; i < node.argumentCount; ++i) {
                arguments.push_back(_ast.arguments[node.firstArgument + i]);
            }
            const String subject = Format("the function '{}'", function->name);
            switch (function->shape) {
                case ExprFunctionShape::Convert:
                    return CheckConversion(node, *function, arguments[0]);
                case ExprFunctionShape::Select:
                    return CheckSelect(node, arguments, hint, subject);
                case ExprFunctionShape::Pack:
                    return CheckPack(node, *function, arguments, subject);
                case ExprFunctionShape::Blend:
                    return CheckBlend(node, arguments, hint, subject);
                case ExprFunctionShape::SameType:
                    break;
            }
            const auto typed = CheckSameType(arguments, hint, subject);
            if (!typed.has_value()) {
                return std::unexpected(typed.error());
            }
            const ExprType type = TypeOf((*typed)[0]);
            const Opcode opcode = OpcodeOf(function->operation, type.program);
            if (opcode == Opcode::Invalid) {
                return NotDefined(node.column, subject, function->operation, type);
            }
            // The row says what it gives: `length` of a vector is a float
            const ProgramType resultType = *ResultTypeOf(opcode);
            TypedNode result;
            result.kind = TypedNodeKind::Operation;
            result.type = resultType == type.program ? type : ExprType(resultType);
            result.opcode = opcode;
            result.column = node.column;
            for (const TypedNodeId operand : *typed) {
                result.operands[result.operandCount++] = operand;
            }
            return Emit(std::move(result));
        }

        TypedResult Checker::CheckDomainCall(const ExprNode& node, const Vector<DomainOperationId>& overloads) {
            Vector<DomainOperationId> candidates;
            for (const DomainOperationId id : overloads) {
                if (ProgramDomain::Operation(id).parameterCount == node.argumentCount) {
                    candidates.push_back(id);
                }
            }
            if (candidates.empty()) {
                Vector<uint8_t> counts;
                for (const DomainOperationId id : overloads) {
                    const uint8_t count = ProgramDomain::Operation(id).parameterCount;
                    if (std::find(counts.begin(), counts.end(), count) == counts.end()) {
                        counts.push_back(count);
                    }
                }
                std::sort(counts.begin(), counts.end());
                Vector<String> words;
                for (const uint8_t count : counts) {
                    words.push_back(Format("{}", static_cast<uint32_t>(count)));
                }
                return Refuse(node.column, Format("'{}' takes {} argument{}, but {} {} given; the signatures are: {}", node.text, JoinWithOr(words), counts.size() == 1 && counts[0] == 1 ? "" : "s",
                                                  node.argumentCount, node.argumentCount == 1 ? "is" : "are", SignaturesOf(overloads)));
            }
            ArenaVector<TypedNodeId> typed;
            String found;
            for (uint32_t i = 0; i < node.argumentCount; ++i) {
                const ExprType first = ExprType::Of(ProgramDomain::Operation(candidates[0]).parameters[i]);
                bool agree = true;
                for (const DomainOperationId id : candidates) {
                    agree = agree && ExprType::Of(ProgramDomain::Operation(id).parameters[i]) == first;
                }
                const TypedResult argument = Check(_ast.arguments[node.firstArgument + i], agree ? Optional<ExprType>(first) : std::nullopt);
                if (!argument.has_value()) {
                    return argument;
                }
                typed.push_back(*argument);
                found += i == 0 ? "" : ", ";
                found += DescribeExprType(TypeOf(*argument));
            }
            for (const DomainOperationId id : candidates) {
                const DomainOperation& operation = ProgramDomain::Operation(id);
                bool matches = true;
                for (size_t i = 0; i < typed.size(); ++i) {
                    matches = matches && ExprType::Of(operation.parameters[i]) == TypeOf(typed[i]);
                }
                if (!matches) {
                    continue;
                }
                TypedNode result;
                result.kind = TypedNodeKind::Operation;
                result.type = ExprType::Of(operation.result);
                result.opcode = Opcode::CallDomain;
                result.immediate = id;
                result.column = node.column;
                for (const TypedNodeId operand : typed) {
                    result.operands[result.operandCount++] = operand;
                }
                return Emit(std::move(result));
            }
            return Refuse(node.column, Format("no overload of '{}' takes ({}); the signatures are: {}", node.text, found, SignaturesOf(overloads)));
        }

        String Checker::ArityMessage(const ExprNode& node, uint32_t arity) {
            return Format("'{}' takes {} argument{}, but {} {} given", node.text, arity, arity == 1 ? "" : "s", node.argumentCount, node.argumentCount == 1 ? "is" : "are");
        }

        String Checker::ReservedNameProblem(StringView name) const {
            if (_declaration.IndexOf(name).has_value()) {
                return Format("'{}' is a level of the context", name);
            }
            return ReservedWordProblem(name);
        }

        TypedResult Checker::CheckPack(const ExprNode& node, const ExprFunction& function, const ArenaVector<ExprNodeId>& arguments, const String& subject) {
            const ExprType componentType = ComponentsOf(function.target).type;
            TypedNode result;
            result.kind = TypedNodeKind::Operation;
            result.type = function.target;
            result.opcode = OpcodeOf(ProgramOperation::Pack, function.target);
            result.column = node.column;
            for (size_t i = 0; i < arguments.size(); ++i) {
                const TypedResult operand = Check(arguments[i], componentType);
                if (!operand.has_value()) {
                    return operand;
                }
                if (TypeOf(*operand) != componentType) {
                    const String convert = IsNumberType(TypeOf(*operand).program) ? Format("; convert it with {}(x)", ProgramTypeName(componentType.program)) : String();
                    return Refuse(_ast[arguments[i]].column,
                                  Format("{} takes {} arguments, but argument {} is {}{}", subject, DescribeExprType(componentType), i + 1, Typed(TypeOf(*operand)), convert));
                }
                result.operands[result.operandCount++] = *operand;
            }
            return Emit(std::move(result));
        }

        TypedResult Checker::CheckBlend(const ExprNode& node, const ArenaVector<ExprNodeId>& arguments, Optional<ExprType> hint, const String& subject) {
            const bool pairIsUntyped = IsUntypedNumber(arguments[0]) && IsUntypedNumber(arguments[1]);
            Optional<ExprType> pairHint = hint;
            Optional<TypedNodeId> weight;
            if (pairIsUntyped && _hasName[arguments[2]]) {
                // The weight tells which number the literals beside it are
                const TypedResult named = Check(arguments[2], std::nullopt);
                if (!named.has_value()) {
                    return named;
                }
                weight = *named;
                if (IsFloatType(TypeOf(*named).program)) {
                    pairHint = TypeOf(*named);
                }
            } else if (pairIsUntyped && !(hint.has_value() && IsNumberType(hint->program)) && ContainsFloatLiteral(arguments[2])) {
                pairHint = ProgramType::Float;
            }
            const auto pair = CheckSameType({arguments[0], arguments[1]}, pairHint, subject);
            if (!pair.has_value()) {
                return std::unexpected(pair.error());
            }
            const ExprType type = TypeOf((*pair)[0]);
            const Opcode opcode = OpcodeOf(ProgramOperation::Lerp, type.program);
            if (opcode == Opcode::Invalid) {
                return NotDefined(node.column, subject, ProgramOperation::Lerp, type);
            }
            const ExprType weightType = IsFloatType(type.program) ? type : ExprType(ProgramType::Float);
            if (!weight.has_value()) {
                const TypedResult checked = Check(arguments[2], weightType);
                if (!checked.has_value()) {
                    return checked;
                }
                weight = *checked;
            }
            if (TypeOf(*weight) != weightType) {
                const uint32_t column = _ast[arguments[2]].column;
                if (IsFloatType(type.program)) {
                    return Refuse(column, Format("{} needs operands of one type, but they are {} and {}: there is no implicit conversion between types{}", subject, DescribeExprType(type),
                                                 DescribeExprType(TypeOf(*weight)), ConvertHint(TypeOf(*weight), type)));
                }
                return Refuse(column, Format("{} needs a float as its third argument when it blends {}, but it is {}{}", subject, DescribeExprType(type), Typed(TypeOf(*weight)),
                                             ConvertHint(TypeOf(*weight), weightType)));
            }
            return EmitOperation(opcode, type, node.column, {(*pair)[0], (*pair)[1], *weight});
        }

        TypedResult Checker::CheckSelect(const ExprNode& node, const ArenaVector<ExprNodeId>& arguments, Optional<ExprType> hint, const String& subject) {
            const TypedResult condition = Check(arguments[0], ProgramType::Bool);
            if (!condition.has_value()) {
                return condition;
            }
            if (TypeOf(*condition) != ProgramType::Bool) {
                return Refuse(_ast[arguments[0]].column, Format("{} needs a bool as its first argument, but it is {}", subject, Typed(TypeOf(*condition))));
            }
            const auto values = CheckSameType({arguments[1], arguments[2]}, hint, subject);
            if (!values.has_value()) {
                return std::unexpected(values.error());
            }
            const ExprType type = TypeOf((*values)[0]);
            if (const auto equality = RequireEquality(node.column, subject, type); !equality.has_value()) {
                return std::unexpected(equality.error());
            }
            return EmitOperation(OpcodeOf(ProgramOperation::Select, type.program), type, node.column, {*condition, (*values)[0], (*values)[1]});
        }

        TypedResult Checker::CheckConversion(const ExprNode& node, const ExprFunction& function, ExprNodeId argument) {
            Optional<ExprType> hint;
            if (IsLiteral(argument)) {
                hint = ContainsFloatLiteral(argument) ? ProgramType::Double : function.target;
            }
            const TypedResult operand = Check(argument, hint);
            if (!operand.has_value()) {
                return operand;
            }
            const ProgramType from = TypeOf(*operand).program;
            if (!IsNumberType(from)) {
                return Refuse(_ast[argument].column, Format("'{}' converts a number, but the argument is {}", function.name, Typed(TypeOf(*operand))));
            }
            if (from == function.target) {
                return *operand;
            }
            return EmitOperation(ConversionOpcode(from, function.target), function.target, node.column, {*operand});
        }

    }  // namespace ExprImpl

    String ReservedWordProblem(StringView name) {
        if (FindExprFunction(name) != nullptr || FindListFunction(name) != nullptr || name == kTableFunction || name == kNamedTableFunction || !ProgramDomain::FindOperations(name).empty()) {
            return Format("'{}' is a function", name);
        }
        const Vector<ProgramType> types = ExprImpl::AllTypes();
        const bool isType = std::any_of(types.begin(), types.end(), [name](ProgramType type) { return ProgramTypeName(type) == name; });
        if (isType || ProgramDomain::FindType(name).has_value()) {
            return Format("'{}' is the name of a type", name);
        }
        return {};
    }

    std::expected<ExprType, ProgramError> CheckExpectedType(const TypeDesc& expected) {
        const Optional<ExprType> want = ExprImpl::ProgramTypeFor(expected);
        if (!want.has_value()) {
            return ExprImpl::Refuse(0, Format("a formula can have the type {}, not '{}'", ExprImpl::ListFormulaTypes(), ExprImpl::DescribeDescriptor(expected)));
        }
        return *want;
    }

    std::expected<TypedExpr, ProgramError> CheckExpression(const ExprAst& ast, const ContextDecl& declaration, const TypeDesc& expected, const CompileOptions& options) {
        ExprImpl::CheckState state(options);
        ExprImpl::Checker checker(ast, state, declaration, options);
        return checker.Run(expected);
    }

    std::expected<void, ProgramError> CheckNamedFormulas(const NamedFormulas& formulas, const ContextDecl& declaration, const CompileOptions& options) {
        CompileOptions withFormulas = options;
        withFormulas.formulas = &formulas;
        for (const NamedFormula& formula : formulas.Entries()) {
            const ScratchScope scratch;
            // The tree of the formula that is the bare name: it stands in no text, so its column is 0
            ExprAst reader;
            ExprNode name;
            name.kind = ExprNodeKind::Name;
            name.text.assign(formula.name.data(), formula.name.size());
            reader.nodes.push_back(std::move(name));
            ExprImpl::CheckState state(withFormulas);
            ExprImpl::Checker checker(reader, state, declaration, withFormulas);
            if (const auto checked = checker.CheckWithoutType(); !checked.has_value()) {
                return checked;
            }
        }
        return {};
    }

}  // namespace BECore
