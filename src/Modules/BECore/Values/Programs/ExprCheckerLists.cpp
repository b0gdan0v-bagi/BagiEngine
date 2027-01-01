#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Values/Programs/Components.h>
#include <BECore/Values/Programs/ExprCheckerImpl.h>
#include <BECore/Values/Programs/Kernels.h>

namespace BECore {

    namespace ExprImpl {

        ReferenceResult Checker::EmitList(StringView path, const TypeDesc& listType, uint32_t offset, SlotRef slot, Optional<TypedNodeId> owner, uint32_t column) {
            const auto element = DescribeListElement(listType);
            if (!element.has_value()) {
                return Refuse(column, Format("path '{}': {}", path, element.error().message));
            }
            const auto layout = MakeListDescriptor(offset, listType);
            if (!layout.has_value()) {
                return Refuse(column, Format("path '{}': {}", path, layout.error()));
            }
            TypedNode node;
            node.kind = TypedNodeKind::List;
            node.slot = slot;
            node.path.assign(path.data(), path.size());
            node.list = *layout;
            node.column = column;
            if (owner.has_value()) {
                node.operands[node.operandCount++] = *owner;
            }
            return Reference{Emit(std::move(node)), &listType, *element};
        }

        TypedNodeId Checker::EmitElementValue(TypedNodeId element, const ExprType& type, uint32_t offset, uint32_t column) {
            const TypedNodeId id = EmitOperation(LoadElemOpcode(type.program), type, column, {element});
            _out.nodes[id].immediate = offset;
            return id;
        }

        TypedResult Checker::EmitElementComponent(TypedNodeId element, const ExprType& type, uint32_t offset, uint32_t index, uint32_t column) {
            const ComponentSet set = ComponentsOf(type.program);
            // A missing element reads `T{}`, and only the whole read gives it for a `Quat`: the identity is not zero in every component
            if (set.stride != ProgramTypeSize(set.type) || type.program == ProgramType::Quat) {
                return EmitExtract(EmitElementValue(element, type, offset, column), type, index, column);
            }
            const uint64_t at = uint64_t{offset} + set.Offset(index);
            if (at > std::numeric_limits<uint32_t>::max()) {
                return Refuse(column, Format("the field is {} bytes into its element, more than a read can address", at));
            }
            return EmitElementValue(element, ExprType(set.type), static_cast<uint32_t>(at), column);
        }

        ReferenceResult Checker::ResolveVariable(const ExprNode& node, const LoopScope& scope, StringView path) {
            TypedNode variable;
            variable.kind = TypedNodeKind::Element;
            variable.loop = scope.loop;
            variable.column = node.column;
            return ResolveInElement(Reference{Emit(std::move(variable)), scope.list, scope.element}, path, node.column, node.text);
        }

        ReferenceResult Checker::ResolveInElement(const Reference& element, StringView path, uint32_t column, StringView text) {
            const TypeDesc& elementType = *element.list->element;
            if (element.element == nullptr) {
                const Optional<ExprType> type = ProgramTypeFor(elementType);
                if (!type.has_value()) {
                    return Refuse(column,
                                  Format("'{}': the elements of this list are {}, and a formula reads only values of the types {}", text, DescribeDescriptor(elementType), JoinTypes(AllTypes())));
                }
                if (path.empty()) {
                    return Reference{EmitElementValue(element.id, *type, 0, column)};
                }
                const auto index = ComponentIndex(*type, path, column);
                if (!index.has_value()) {
                    return std::unexpected(index.error());
                }
                return Wrap(EmitElementComponent(element.id, *type, 0, *index, column));
            }
            if (path.empty()) {
                return element;
            }
            const auto link = LinkElementField(*element.element, path);
            if (!link.has_value()) {
                if (const Optional<TypedResult> component = CheckElementComponent(element, path, column)) {
                    return Wrap(*component);
                }
                return Refuse(column, link.error().message);
            }
            if (link->type->kind == TypeKind::List) {
                return EmitList(text, *link->type, link->offset, SlotRef{}, element.id, column);
            }
            const Optional<ExprType> type = ProgramTypeFor(*link->type);
            if (!type.has_value()) {
                return Refuse(column, FieldOfAnotherType(text, link->type));
            }
            return Reference{EmitElementValue(element.id, *type, link->offset, column)};
        }

        Optional<TypedResult> Checker::CheckElementComponent(const Reference& element, StringView path, uint32_t column) {
            const size_t last = path.rfind('.');
            if (last == StringView::npos) {
                return std::nullopt;
            }
            const auto prefix = LinkElementField(*element.element, path.substr(0, last));
            const Optional<ExprType> type = prefix.has_value() ? ProgramTypeFor(*prefix->type) : std::nullopt;
            if (!type.has_value()) {
                return std::nullopt;
            }
            const auto index = ComponentIndex(*type, path.substr(last + 1), column);
            if (!index.has_value()) {
                return TypedResult(std::unexpected(index.error()));
            }
            return EmitElementComponent(element.id, *type, prefix->offset, *index, column);
        }

        ReferenceResult Checker::CheckIndex(ExprNodeId id) {
            const ExprNode& node = _ast[id];
            const ReferenceResult base = CheckReference(node.first);
            if (!base.has_value()) {
                return base;
            }
            const TypedNode& baseNode = _out.nodes[base->id];
            if (baseNode.kind != TypedNodeKind::List) {
                const String what = baseNode.kind == TypedNodeKind::Element ? Format("{}, an element of a list", DescribeElements(*base)) : Typed(baseNode.type);
                return Refuse(node.column, Format("'{}' is {} and has no elements: '[' reads an element of a list", Describe(node.first), what));
            }
            const TypedResult index = CheckTableIndex(node.second, Format("the list '{}'", Describe(node.first)));
            if (!index.has_value()) {
                return std::unexpected(index.error());
            }
            TypedNode element;
            element.kind = TypedNodeKind::Element;
            element.column = node.column;
            element.operands[element.operandCount++] = base->id;
            element.operands[element.operandCount++] = *index;
            return ResolveInElement(Reference{Emit(std::move(element)), base->list, base->element}, StringView(), node.column, Describe(id));
        }

        TypedResult Checker::CheckListFunction(const ExprNode& node, const ExprListFunction& function, Optional<ExprType> hint) {
            if (node.argumentCount != function.arity) {
                return Refuse(node.column, ArityMessage(node, function.arity));
            }
            const String subject = Format("the function '{}'", function.name);
            if (function.isFold) {
                return CheckFold(node, function, hint);
            }
            const auto list = RequireList(_ast.arguments[node.firstArgument], subject);
            if (!list.has_value()) {
                return std::unexpected(list.error());
            }
            return EmitOperation(Opcode::ListSize, ProgramType::Int32, node.column, {list->id});
        }

        String Checker::VariableNameProblem(StringView name) const {
            if (String problem = ReservedNameProblem(name); !problem.empty()) {
                return problem;
            }
            if (FindConstant(name) != nullptr) {
                return Format("'{}' is a constant", name);
            }
            if (FindFormula(name).has_value()) {
                return Format("'{}' is a named formula", name);
            }
            if (const LoopScope* outer = FindScope(name)) {
                return Format("'{}' is already the element of the enclosing loop over '{}'", name, Describe(outer->source));
            }
            return {};
        }

        TypedResult Checker::CheckFold(const ExprNode& node, const ExprListFunction& function, Optional<ExprType> hint) {
            const String subject = Format("the function '{}'", function.name);
            const ExprNodeId listSource = _ast.arguments[node.firstArgument];
            const ExprNodeId nameSource = _ast.arguments[node.firstArgument + 1];
            const ExprNodeId bodySource = _ast.arguments[node.firstArgument + 2];
            const auto list = RequireList(listSource, subject);
            if (!list.has_value()) {
                return std::unexpected(list.error());
            }
            const ExprNode& nameNode = _ast[nameSource];
            const uint32_t nameColumn = nameNode.column;
            if (nameNode.kind != ExprNodeKind::Name || nameNode.text.find('.') != String::npos) {
                return Refuse(nameColumn, Format("{} names the element in its second argument: a plain name, as {}(list, v, ...), not a value or a path", subject, function.name));
            }
            if (const String problem = VariableNameProblem(nameNode.text); !problem.empty()) {
                return Refuse(nameColumn, Format("{} names the element in its second argument, but {}: use a name of its own, for example v", subject, problem));
            }
            const uint32_t loop = _state.loopCount++;
            _scopes.push_back(LoopScope{nameNode.text, loop, list->list, list->element, listSource});
            const bool isNumberFold = function.fold == FoldKind::Sum || function.fold == FoldKind::Min || function.fold == FoldKind::Max;
            const Optional<ExprType> bodyHint = isNumberFold ? (hint.has_value() && IsNumberType(hint->program) ? hint : std::nullopt) : Optional<ExprType>(ProgramType::Bool);
            const TypedResult body = Check(bodySource, bodyHint);
            _scopes.pop_back();
            if (!body.has_value()) {
                return body;
            }
            const ExprType bodyType = TypeOf(*body);
            const uint32_t bodyColumn = _ast[bodySource].column;
            ExprType resultType = ProgramType::Int32;
            if (isNumberFold) {
                if (!IsNumberType(bodyType.program)) {
                    return Refuse(bodyColumn, Format("{} needs a number body (an int, int64, float or double), but this one is {}: read a number of the element, or convert it with int(x)", subject,
                                                     Typed(bodyType)));
                }
                resultType = bodyType;
            } else {
                if (bodyType != ProgramType::Bool) {
                    return Refuse(bodyColumn, Format("{} needs a bool body, but this one is {}: compare it, for example with != 0", subject, Typed(bodyType)));
                }
                resultType = function.fold == FoldKind::Count ? ProgramType::Int32 : ProgramType::Bool;
            }
            TypedNode fold;
            fold.kind = TypedNodeKind::Fold;
            fold.type = resultType;
            fold.fold = function.fold;
            fold.loop = loop;
            fold.body = *body;
            fold.column = node.column;
            fold.operands[fold.operandCount++] = list->id;
            return Emit(std::move(fold));
        }

        ReferenceResult Checker::RequireList(ExprNodeId source, const String& subject) {
            const ReferenceResult reference = CheckReference(source);
            if (!reference.has_value()) {
                return reference;
            }
            const TypedNode& node = _out.nodes[reference->id];
            if (node.kind == TypedNodeKind::List) {
                return reference;
            }
            const String what = node.kind == TypedNodeKind::Element ? Format("{}, an element of a list", DescribeElements(*reference)) : Typed(node.type);
            return Refuse(_ast[source].column, Format("{} needs a list as its first argument, but '{}' is {}", subject, Describe(source), what));
        }

    }  // namespace ExprImpl

}  // namespace BECore
