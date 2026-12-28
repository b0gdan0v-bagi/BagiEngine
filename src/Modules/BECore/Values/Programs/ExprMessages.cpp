#include "ExprMessages.h"

#include <BECore/Values/Programs/Components.h>
#include <BECore/Values/Programs/Kernels.h>

namespace BECore {

    namespace ExprImpl {

        namespace {

            /// A message lists this many enumerators of an enum and says how many it left out
            constexpr size_t kMaxEnumeratorsListed = 8;

            String DomainTypeName(DomainTypeId id) {
                return String(ProgramDomain::Type(id).name.ToStringView());
            }

            /// The enumerators as a message lists them: `Fire, Water, Earth`, and the number left out of a long list
            String EnumeratorList(const TypeDesc& enumeration) {
                String text;
                const size_t shown = std::min(enumeration.names.size(), kMaxEnumeratorsListed);
                for (size_t i = 0; i < shown; ++i) {
                    text += i == 0 ? "" : ", ";
                    text.append(enumeration.names[i].data(), enumeration.names[i].size());
                }
                if (shown < enumeration.names.size()) {
                    text += Format(", ... ({} more)", enumeration.names.size() - shown);
                }
                return text;
            }

            /// `popcount(mask) -> int`
            String SignatureOf(const DomainOperation& operation) {
                String parameters;
                for (size_t i = 0; i < operation.parameterCount; ++i) {
                    parameters += i == 0 ? "" : ", ";
                    parameters += DescribeExprType(ExprType::Of(operation.parameters[i]));
                }
                return Format("{}({}) -> {}", operation.name.ToStringView(), parameters, DescribeExprType(ExprType::Of(operation.result)));
            }

        }  // namespace

        std::unexpected<ProgramError> Refuse(uint32_t column, String message) {
            return std::unexpected(ProgramError{std::move(message), column});
        }

        // The types a descriptor can be matched against: every program type but `Enum`, whose descriptor is the field's own
#define BE_CHECKER_DESCRIBABLE_TYPES(X, Op) BE_PROGRAM_TYPES_SCALARS(X, Op) BE_PROGRAM_TYPES_MATH(X, Op) BE_PROGRAM_TYPES_STRING(X, Op)

        Optional<ExprType> ProgramTypeFor(const TypeDesc& type) {
            if (type.kind == TypeKind::Enum) {
                return ExprType::OfEnum(type);
            }
#define BE_PROGRAM_TYPE_FOR(Unused, Name, Cpp)                                                                                                                                                         \
    if (SameType(type, DescribeType<Cpp>())) {                                                                                                                                                         \
        return ExprType(ProgramType::Name);                                                                                                                                                            \
    }
            BE_CHECKER_DESCRIBABLE_TYPES(BE_PROGRAM_TYPE_FOR, Unused)
#undef BE_PROGRAM_TYPE_FOR
            // The types a game registered come after the engine's rows: a descriptor an engine row matches is never a registered type
            if (const Optional<DomainTypeId> domain = ProgramDomain::FindTypeByDescriptor(type)) {
                return ExprType::OfDomain(*domain);
            }
            return std::nullopt;
        }

        String JoinWithOr(const Vector<String>& words) {
            String text;
            for (size_t i = 0; i < words.size(); ++i) {
                if (i > 0) {
                    text += i + 1 == words.size() ? " or " : ", ";
                }
                text += words[i];
            }
            return text;
        }

        String JoinTypes(const Vector<ProgramType>& types) {
            Vector<String> names;
            for (const ProgramType type : types) {
                names.push_back(String(ProgramTypeName(type)));
            }
            return JoinWithOr(names);
        }

        Vector<ProgramType> AllTypes() {
            Vector<ProgramType> types;
            for (const ProgramType type : EnumUtils<ProgramType>::Values()) {
                // The registered types of a game are no type the messages can name as a group; the checker names each by its own name
                if (type != ProgramType::Domain) {
                    types.push_back(type);
                }
            }
            return types;
        }

        String ListFormulaTypes() {
            Vector<String> names;
            for (const ProgramType type : AllTypes()) {
                names.push_back(String(ProgramTypeName(type)));
            }
            for (DomainTypeId id = 0; id < ProgramDomain::TypeCount(); ++id) {
                names.push_back(DomainTypeName(id));
            }
            return JoinWithOr(names);
        }

        String TypesWith(ProgramOperation operation) {
            Vector<ProgramType> types;
            for (const ProgramType type : AllTypes()) {
                if (OpcodeOf(operation, type) != Opcode::Invalid) {
                    types.push_back(type);
                }
            }
            return JoinTypes(types);
        }

        String MixedPairsOf(ProgramOperation operation) {
            String text;
            for (const ProgramType lhs : AllTypes()) {
                for (const ProgramType rhs : AllTypes()) {
                    if (MixedOpcodeOf(operation, lhs, rhs) != Opcode::Invalid) {
                        text += text.empty() ? "; mixed pairs: " : ", ";
                        text += Format("{} {} {}", ProgramTypeName(lhs), OperatorSymbol(operation), ProgramTypeName(rhs));
                    }
                }
            }
            return text;
        }

        bool TakesPartIn(ProgramOperation operation, ProgramType type) {
            if (OpcodeOf(operation, type) != Opcode::Invalid) {
                return true;
            }
            for (const ProgramType other : AllTypes()) {
                if (MixedOpcodeOf(operation, type, other) != Opcode::Invalid || MixedOpcodeOf(operation, other, type) != Opcode::Invalid) {
                    return true;
                }
            }
            return false;
        }

        Optional<ProgramType> ScalarOfVector(ProgramType type) {
            switch (type) {
                case ProgramType::Vec2:
                case ProgramType::Vec3:
                case ProgramType::Vec4:
                    return ProgramType::Float;
                case ProgramType::IVec2:
                    return ProgramType::Int32;
                default:
                    return std::nullopt;
            }
        }

        String TypesWithComponents() {
            Vector<ProgramType> types;
            for (const ProgramType type : AllTypes()) {
                if (ComponentsOf(type).count > 0) {
                    types.push_back(type);
                }
            }
            return JoinTypes(types);
        }

        String JoinComponentNames(const ComponentSet& set) {
            String text;
            for (uint32_t i = 0; i < set.count; ++i) {
                text += i == 0 ? "" : ", ";
                text.append(set.names[i].data(), set.names[i].size());
            }
            return text;
        }

        String DescribeExprType(const ExprType& type) {
            if (type.program == ProgramType::Domain && type.domain != kNoDomainType) {
                return DomainTypeName(type.domain);
            }
            const StringView name = ProgramTypeName(type.program);
            if (type.program == ProgramType::Enum && type.enumeration != nullptr) {
                return Format("{} {{{}}}", name, EnumeratorList(*type.enumeration));
            }
            return String(name);
        }

        String Typed(const ExprType& type) {
            const String name = DescribeExprType(type);
            const bool vowel = StringView("aeiou").find(name.front()) != StringView::npos;
            return Format("{} {}", vowel ? "an" : "a", name);
        }

        String SignaturesOf(const Vector<DomainOperationId>& operations) {
            String text;
            for (const DomainOperationId id : operations) {
                text += text.empty() ? "" : "; ";
                text += SignatureOf(ProgramDomain::Operation(id));
            }
            return text;
        }

        String JoinNames(const Vector<String>& names) {
            String text;
            for (const String& name : names) {
                text += text.empty() ? "" : ", ";
                text += name;
            }
            return text;
        }

        String DomainTypeHas(DomainTypeId id) {
            Vector<String> names;
            if (ProgramDomain::Type(id).equality == DomainEquality::Bitwise) {
                names = {"==", "!=", "select"};
            }
            for (DomainOperationId operationId = 0; operationId < ProgramDomain::OperationCount(); ++operationId) {
                const DomainOperation& operation = ProgramDomain::Operation(operationId);
                for (size_t i = 0; i < operation.parameterCount; ++i) {
                    const String name(operation.name.ToStringView());
                    if (operation.parameters[i].domain == id && std::find(names.begin(), names.end(), name) == names.end()) {
                        names.push_back(name);
                        break;
                    }
                }
            }
            return names.empty() ? String("nothing") : JoinNames(names);
        }

        String DescribeDescriptor(const TypeDesc& type) {
            switch (type.kind) {
                case TypeKind::Object:
                case TypeKind::Pointer:
                    return String(type.ObjectName());
                case TypeKind::Opaque:
                case TypeKind::Value:
                    return String(type.opaqueName);
                default:
                    return String(TypeKindName(type.kind));
            }
        }

        String ConvertHint(const ExprType& from, const ExprType& to) {
            if (!IsNumberType(from.program) || !IsNumberType(to.program)) {
                return {};
            }
            return Format("; convert one side explicitly: {}(x) or {}(x)", ProgramTypeName(to.program), ProgramTypeName(from.program));
        }

        Vector<String> FunctionNames() {
            Vector<String> names;
            for (const ExprFunction& function : kExprFunctions) {
                names.push_back(String(function.name));
            }
            names.push_back(String(kTableFunction));
            names.push_back(String(kNamedTableFunction));
            // An operation has one name for all its overloads
            for (DomainOperationId id = 0; id < ProgramDomain::OperationCount(); ++id) {
                const String name(ProgramDomain::Operation(id).name.ToStringView());
                if (std::find(names.begin(), names.end(), name) == names.end()) {
                    names.push_back(name);
                }
            }
            for (const ExprListFunction& function : kListFunctions) {
                if (FindExprFunction(function.name) == nullptr) {
                    names.push_back(String(function.name));
                }
            }
            return names;
        }

        bool IsComparison(ProgramOperation operation) {
            return operation == ProgramOperation::Eq || operation == ProgramOperation::Ne || operation == ProgramOperation::Lt || operation == ProgramOperation::Le ||
                   operation == ProgramOperation::Gt || operation == ProgramOperation::Ge;
        }

        bool IsArithmetic(ProgramOperation operation) {
            return operation == ProgramOperation::Add || operation == ProgramOperation::Sub || operation == ProgramOperation::Mul || operation == ProgramOperation::Div ||
                   operation == ProgramOperation::Mod;
        }

        bool IsLogic(ProgramOperation operation) {
            return operation == ProgramOperation::And || operation == ProgramOperation::Or;
        }

    }  // namespace ExprImpl

}  // namespace BECore
