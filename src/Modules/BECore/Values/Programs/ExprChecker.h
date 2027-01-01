#pragma once

#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Programs/CompileOptions.h>
#include <BECore/Values/Programs/Domain/ProgramDomain.h>
#include <BECore/Values/Programs/ExprAst.h>
#include <BECore/Values/Programs/ExprFunctions.h>
#include <BECore/Values/Programs/Instruction.h>
#include <BECore/Values/Programs/Lists/ListImage.h>
#include <BECore/Values/Programs/Opcode.h>
#include <BECore/Values/Programs/Program.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The place of a node in `TypedExpr::nodes`; an operand is always an earlier node
    using TypedNodeId = uint32_t;

    CORE_ENUM(TypedNodeKind, uint8_t, Constant, Slot, Operation, List, Element, Fold)

    /// The most operands a node has: `vec4(a, b, c, d)`, `quat` and `color`
    inline constexpr size_t kMaxTypedOperands = 4;

    /**
     * @brief The type of a node of a formula: a program type and, for `Enum`, which enum, for `Domain`, which registered type
     *
     * The register image of every enum is the index of the enumerator and that of every registered type is its bytes, so the opcodes cannot tell two enums or two registered types
     * apart; the checker can, and two enum types are equal when their descriptors are `SameType`, two registered types when their ids are. `enumeration` is the descriptor of a field
     * or of the type asked for: static data of the reflection, so a pointer to it stays valid.
     */
    struct ExprType {
        ProgramType program = ProgramType::Int32;
        /// `Enum` only
        const TypeDesc* enumeration = nullptr;
        /// `Domain` only: the type in the registry of a game's types (`Domain/CLAUDE.md`)
        DomainTypeId domain = kNoDomainType;

        constexpr ExprType() = default;
        constexpr ExprType(ProgramType type) : program(type) {}

        [[nodiscard]] static ExprType OfEnum(const TypeDesc& descriptor) {
            ExprType type(ProgramType::Enum);
            type.enumeration = &descriptor;
            return type;
        }

        [[nodiscard]] static ExprType OfDomain(DomainTypeId id) {
            ExprType type(ProgramType::Domain);
            type.domain = id;
            return type;
        }

        /// The type of an argument or the result of a registered operation
        [[nodiscard]] static ExprType Of(const DomainValueType& type) {
            if (type.type == ProgramType::Enum && type.enumType != nullptr) {
                return OfEnum(*type.enumType);
            }
            return type.IsDomain() ? OfDomain(type.domain) : ExprType(type.type);
        }

        [[nodiscard]] bool operator==(const ExprType& other) const {
            if (program != other.program) {
                return false;
            }
            if (program == ProgramType::Domain) {
                return domain == other.domain;
            }
            if (program != ProgramType::Enum || enumeration == nullptr || other.enumeration == nullptr) {
                return program != ProgramType::Enum || enumeration == other.enumeration;
            }
            return SameType(*enumeration, *other.enumeration);
        }
    };

    /**
     * @brief A node of a checked formula: a value (`Constant`, `Slot`, `Operation`: it has a program type) or one of the three nodes of lists
     *
     * `Constant`: the register image of a literal already of its type. `Slot`: a field of a context object (`slot`, and the path as written; a field of a registered type has
     * `type.domain`). `Operation`: an opcode applied to `operandCount` earlier nodes, a conversion included; `Select` has its condition first, a mixed operation (`vec3 * float`) its left operand
     * first. An inline table (`at`) is an `Operation` of `LoadTable` with the index as its one operand and its entries in `entries`: whether they are constants is the lowering's to say. Nothing is
     * left untyped: a literal took the type of its place.
     *
     * `List`, `Element` and `Fold` are **not values** (a list and an element have no program type, `type` holds nothing for them; only a `Fold` has a type, its result's): they are what
     * the operations over lists take. `List`: the list field of a level (`slot.level`, `list` its layout, no operand) or of an element (operand 0 the `Element` node); `path` is the path as
     * written. `Element`: the variable of a loop (`loop` its number, no operand) or `list[i]` (operands: the `List` node and the index). A field of an element is an `Operation` of the
     * `LoadElem` row of its type (operand 0 the `Element` node, `immediate` its offset), `size` one of `ListSize` (operand 0 a `List` node, an `int`). `Fold`: operand 0 the `List` node, `fold`
     * its kind, `loop` the number of its variable and `body` the node it computes per element; the body's nodes come before the `Fold` in the array like any operand, but only a walk from
     * the root reaches them, since they are computed inside the loop.
     */
    struct TypedNode {
        TypedNodeKind kind = TypedNodeKind::Constant;
        ExprType type;
        Opcode opcode = Opcode::Invalid;
        uint8_t operandCount = 0;
        Array<TypedNodeId, kMaxTypedOperands> operands{};
        RegisterImage constant{};
        SlotRef slot{};
        ArenaString path;
        /// `Operation`: the immediate of the instruction when the opcode has one (the index of a component for `Extract`, the operation id for `CallDomain`)
        uint32_t immediate = 0;
        /// `LoadTable`: the nodes of the entries, in order
        ArenaVector<TypedNodeId> entries;
        /// `List`: where the list sits in its object and how it is walked
        ListDescriptor list;
        /// `Element` of a variable and `Fold`: the number of the loop, given by the checker in the order it meets the folds
        uint32_t loop = 0;
        FoldKind fold = FoldKind::Count;
        /// `Fold`: the node computed for each element
        TypedNodeId body = 0;
        uint32_t column = 0;
    };

    /**
     * @brief A formula that passed the checker, in post-order: the root is the last node
     *
     * A named formula that is read is typed once and every reference is its node, so the nodes are a tree unless names are read, and then a graph without cycles that is still in post-order.
     *
     * The nodes, their entries and their paths are on the thread's scratch arena, so a typed formula belongs to the `ScratchScope` that is alive when `CheckExpression` runs and must not
     * outlive it, be stored in a longer-lived object or cross threads (`Memory/CLAUDE.md`, "Scratch arena and scopes"); what is kept (a path, a program) is copied to engine containers first.
     */
    struct TypedExpr {
        ArenaVector<TypedNode> nodes;
        TypedNodeId root = 0;
        ExprType type;
        /// The nodes of the named formulas that are read more than once or inside the body of a loop, ascending (so an operand comes before what reads it); two names may stand for
        /// one node, which is then listed twice. Each is to be computed once, before what reads it
        ArenaVector<TypedNodeId> sharedNodes;

        [[nodiscard]] const TypedNode& operator[](TypedNodeId id) const {
            return nodes[id];
        }
    };

    /**
     * @brief Types a parsed formula against the declared context and the type its field has
     *
     * Every name path is linked with `LinkSlot` (so its messages, `did you mean` and the list of fields come from there) and must name a field of a program type or of a
     * reflected enum. There is no implicit conversion: two operands of two types are an error that says so, and the result must be exactly @p expected. An integer literal
     * takes the type of the operand beside it, or @p expected (int, int64, float or double); a float literal is float or double and an error where an integer is needed. A
     * bare name that is no level and no function is an enumerator when the type beside it (the other operand, the other value of `select`, @p expected) is an enum; a
     * `'text'` is a string. A component (`caster.velocity.x`, `lerp(a, b, t).y`) is a slot at the component's offset where the field stores it as the program computes with it, else
     * an `Extract`; two operands of two types are a mixed pair (`vec3 * float`) when `BE_PROGRAM_MIXED_ROWS` has it, and a literal beside a vector takes its scalar. A division or a
     * modulo by a literal zero, an operator or a function a type lacks, a component a type lacks, a wrong number of arguments and an @p expected outside the program types are
     * errors. An error is `{message, column of the node}`; the one about @p expected has column 0.
     *
     * A call of a name that is no engine function is looked up among the operations a game registered (`ProgramDomain`): the argument count picks the overloads, an argument is
     * checked with its parameter's type as the hint when the overloads agree on it, and the argument types pick one; the node is an `Operation` of `CallDomain` whose `immediate` is
     * the operation id. A field of a registered type is a `Slot` of type `Domain`; `==`, `!=` and `select` of it are refused when the type has no bitwise equality.
     *
     * `ByLevel('Name', i)` is read from `options.tables` here: its entries are copied into constant nodes of the type beside it (an `int`, `int64`, `float` or `double`, else `double`),
     * so the lowering sees an inline table and the program keeps nothing of the provider.
     *
     * A name, or the first segment of a dotted one, is looked up as a loop variable, then as a formula of `options.formulas`, then as the rest: a named formula wins over an
     * enumerator, and one whose name is a level, a function, a type or a registered operation is refused where it is read. The formula it names is parsed and checked against the
     * same declaration, once, with no hint of a type and no loop variable in sight, so its type is the one its own text has; the result must be a value, and `.x` after the name is a
     * component of it. A formula with all it reads obeys the limits of one text: their parts together are at most `ExprLimits::kMaxNodes`, and the walk through the names goes no
     * deeper than the highest tree. An error inside a formula has the column of the reference in the text that was given and the message `named formula 'x', column N: ...`, N a
     * byte of the formula's own text; a cycle of names and the two limits are said once, whatever the chain.
     *
     * It returns containers of the thread's scratch arena and opens no scope of its own: the caller holds the `ScratchScope` and copies what it keeps before the scope ends.
     */
    [[nodiscard]] std::expected<TypedExpr, ProgramError> CheckExpression(const ExprAst& ast, const ContextDecl& declaration, const TypeDesc& expected, const CompileOptions& options = {});

    /**
     * @brief Checks every formula of @p formulas against @p declaration, whether something reads it or not: what a loader asks when the set is declared
     *
     * In the order of the set, each as a formula that is its bare name would read it, so one that passes can be read; `options.formulas` is not looked at. The first refusal is the
     * answer, with column 0 and the message `named formula 'x', column N: ...` (a cycle, a limit and a name that cannot be a formula's say so themselves). It makes no program,
     * holds its own `ScratchScope` and keeps nothing of its arguments.
     */
    [[nodiscard]] std::expected<void, ProgramError> CheckNamedFormulas(const NamedFormulas& formulas, const ContextDecl& declaration, const CompileOptions& options = {});

    /// Why @p name is taken by the language or an app, as a function or a type: what no name of a document's own may be. Empty when it is free
    [[nodiscard]] String ReservedWordProblem(StringView name);

    /// The type a field of the type @p expected has in a formula (for an enum, with its descriptor), or the error that lists the types a formula can have: asked before the text is read, so a field no
    /// formula can fill says so first
    [[nodiscard]] std::expected<ExprType, ProgramError> CheckExpectedType(const TypeDesc& expected);

}  // namespace BECore
