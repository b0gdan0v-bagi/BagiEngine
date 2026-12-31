#pragma once

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/Programs/ExprFunctions.h>
#include <BECore/Values/Programs/ExprMessages.h>

// Private to the `Expr*.cpp` files of the checker: the public interface is `ExprChecker.h`

namespace BECore {

    namespace ExprImpl {

        using TypedResult = std::expected<TypedNodeId, ProgramError>;

        constexpr uint64_t kInt32MagnitudeLimit = uint64_t{1} << 31;
        constexpr uint64_t kInt64MagnitudeLimit = uint64_t{1} << 63;
        /// What a formula of the greatest height takes, so only a walk through named formulas can go beyond it
        constexpr uint32_t kMaxCheckDepth = ExprLimits::kMaxTreeHeight + 1;

        /// What a name or a path of a formula stands for when it is not a value: the node (a `List` or an `Element`, else any node) and what the list holds. `list` is the type of the
        /// list (of an `Element`, the list it is an element of) and `element` the class of its elements, null for a list of scalars
        struct Reference {
            TypedNodeId id = 0;
            const TypeDesc* list = nullptr;
            const TypeInfo* element = nullptr;
        };

        using ReferenceResult = std::expected<Reference, ProgramError>;

        /// A loop variable in scope: the body of its fold only
        struct LoopScope {
            ArenaString name;
            uint32_t loop = 0;
            const TypeDesc* list = nullptr;
            const TypeInfo* element = nullptr;
            /// The node of the list as the source wrote it, described only for the message of a name that is taken
            ExprNodeId source = 0;
        };

        /// What a compile knows of one named formula
        struct FormulaUse {
            /// The node of its value, once it has been typed
            Optional<TypedNodeId> node;
            uint32_t references = 0;
            bool readInLoop = false;
        };

        /// What the checker of a formula and the checkers of the named formulas it reads share
        struct CheckState {
            explicit CheckState(const CompileOptions& options) : formulas(options.formulas != nullptr ? options.formulas->Entries().size() : 0) {}

            TypedExpr out;
            /// By the place of the formula in the set
            ArenaVector<FormulaUse> formulas;
            /// The places of the formulas being typed, outermost first
            ArenaVector<size_t> chain;
            /// The parts of the text that was given and of every named formula typed so far
            size_t astNodes = 0;
            uint32_t depth = 0;
            uint32_t loopCount = 0;
            /// The error on its way up is about the whole chain of names, so no formula on the way adds itself to the message
            bool chainError = false;
        };

        /// One level of the walk of a compile, for as long as it lives
        class Descent {
        public:
            explicit Descent(uint32_t& depth) : _depth(depth) {
                ++_depth;
            }
            ~Descent() {
                --_depth;
            }

            Descent(const Descent&) = delete;
            Descent& operator=(const Descent&) = delete;
            Descent(Descent&&) = delete;
            Descent& operator=(Descent&&) = delete;

        private:
            uint32_t& _depth;
        };

        class Checker {
        public:
            Checker(const ExprAst& ast, CheckState& state, const ContextDecl& declaration, const CompileOptions& options);

            std::expected<TypedExpr, ProgramError> Run(const TypeDesc& expected);

            /// Types the text with no type asked for and gives only the verdict
            std::expected<void, ProgramError> CheckWithoutType();

        private:
            std::unexpected<ProgramError> RefuseChain(uint32_t column, String message);

            std::unexpected<ProgramError> TooDeep(uint32_t column);

            TypedNodeId Emit(TypedNode node);

            TypedNodeId EmitOperation(Opcode opcode, const ExprType& type, uint32_t column, std::initializer_list<TypedNodeId> operands);

            [[nodiscard]] const ExprType& TypeOf(TypedNodeId id) const;

            /// The hint is what a literal without a type of its own becomes: the type of the operand beside it, or the type the whole formula has
            TypedResult Check(ExprNodeId id, Optional<ExprType> hint);

            // Literals

            /// A number, or minus before one: the only things whose type is not their own
            [[nodiscard]] bool IsLiteral(ExprNodeId id) const;

            /// Numbers and arithmetic over them only: such a subtree has no type of its own and takes the one of the operand beside it
            [[nodiscard]] bool IsUntypedNumber(ExprNodeId id) const;

            [[nodiscard]] bool ContainsFloatLiteral(ExprNodeId id) const;

            TypedResult CheckLiteral(ExprNodeId id, Optional<ExprType> hint);

            [[nodiscard]] bool LiteralIsZero(ExprNodeId id) const;

            // Names

            /// A name or a path as a value: a list or an element is refused with the way to read it
            TypedResult CheckName(ExprNodeId id, Optional<ExprType> hint);

            /// What a name or a path stands for: a loop variable (or a field of its element), a field of a level, or a list
            ReferenceResult ResolveName(ExprNodeId id, Optional<ExprType> hint);

            static ReferenceResult Wrap(const TypedResult& result);

            [[nodiscard]] const LoopScope* FindScope(StringView name) const;

            /// The source of a node as a message names it: the path, `list[0]`, `f(...)`; what has no short form is "the expression"
            [[nodiscard]] String Describe(ExprNodeId id) const;

            /// What a list holds as a message names it: the class of its elements or the type of its scalars
            static String DescribeElements(const Reference& list);

            /// A reference where a value is needed: a list and an element are not values, and the message says how to read them
            TypedResult AsValue(ExprNodeId id, const ReferenceResult& reference);

            static String FirstFieldName(const TypeInfo& type);

            TypedNodeId EmitSlot(StringView path, const ExprType& type, SlotRef slot, uint32_t column);

            // Constants of the options

            [[nodiscard]] const CompileConstant* FindConstant(StringView name) const;

            /// The node of @p constant; @p members, the segments after its name, are refused as any double's
            ReferenceResult ResolveConstant(const CompileConstant& constant, StringView members, uint32_t column);

            // Named formulas

            /// The place of the formula of @p name in the set
            [[nodiscard]] Optional<size_t> FindFormula(StringView name) const;

            [[nodiscard]] Vector<String> FormulaNames() const;

            /// The value of the formula at @p index of the set, or what @p members, the segments after its name, read of its components
            ReferenceResult ResolveFormula(size_t index, StringView members, uint32_t column);

            /// The node of the formula at @p index of the set: typed at its first reference, the same node at every other. @p column is the reference's, in this checker's text
            TypedResult ReadFormula(size_t index, uint32_t column);

            /// Types the text of a named formula with a checker of its own over its own tree, writing into the same typed formula: no loop variable of this checker is in its sight
            TypedResult CheckFormulaText(StringView text);

            void ListSharedNodes();

            // Components

            /// The index of the component @p name of @p type, or the error that says what the type has
            std::expected<uint32_t, ProgramError> ComponentIndex(const ExprType& type, StringView name, uint32_t column) const;

            /// The component @p index of the value of @p base, computed by the program
            TypedNodeId EmitExtract(TypedNodeId base, const ExprType& type, uint32_t index, uint32_t column);

            /// A component of an expression (`lerp(a, b, t).y`) or a field of an element: the members after a base are read together, `list[i].a.b` is one path through the element's type
            ReferenceResult ResolveMember(ExprNodeId id);

            /// Any node as what it stands for: a list or an element where the syntax makes one, else the value
            ReferenceResult CheckReference(ExprNodeId id);

            // Lists and elements

            /// The list node of a list field: of a level (@p slot) or of the element @p owner
            ReferenceResult EmitList(StringView path, const TypeDesc& listType, uint32_t offset, SlotRef slot, Optional<TypedNodeId> owner, uint32_t column);

            /// The read of the field at @p offset of an element, of the type @p type
            TypedNodeId EmitElementValue(TypedNodeId element, const ExprType& type, uint32_t offset, uint32_t column);

            /// The component @p index of the field of @p type at @p offset of an element: a read at the component's offset where that gives what the whole read and an `Extract` would
            TypedResult EmitElementComponent(TypedNodeId element, const ExprType& type, uint32_t offset, uint32_t index, uint32_t column);

            /// A loop variable and what follows it (`v`, `v.suit`, `v.tiles`, `v.position.x`)
            ReferenceResult ResolveVariable(const ExprNode& node, const LoopScope& scope, StringView path);

            /**
             * What @p path (the fields after an element, `a.b.c`) stands for in the element @p element of a list: a value (a `LoadElem`), a list of the element, or the element itself
             * for an empty path of an object. An element that is a scalar is the value read at its start, and `.x` is a component of it. @p text names the source in messages.
             */
            ReferenceResult ResolveInElement(const Reference& element, StringView path, uint32_t column, StringView text);

            /// `position.x` of an element, as `CheckComponentPath` reads `caster.position.x`: null when the path is no field of a type with components and one more segment
            Optional<TypedResult> CheckElementComponent(const Reference& element, StringView path, uint32_t column);

            /// `list[i]`: the element, or the value of an element that is a scalar
            ReferenceResult CheckIndex(ExprNodeId id);

            /**
             * A path that names no field as a whole may be a field of a type with components and one more segment (`caster.velocity.x`, `caster.span.offset.x`). Where the field
             * stores the component as the program computes with it, the component is a slot of its own at its offset: one load. A `Color` channel is a byte, so it is an `Extract` of
             * the field. Null when the path is no such thing (the message of the whole path is then the better one).
             */
            Optional<TypedResult> CheckComponentPath(const ExprNode& node);

            /// The type of the fixed field at the end of @p path, null when the path does not name one: the answers of `LinkSlot` stay the messages of every other case
            [[nodiscard]] const TypeDesc* FieldDescriptor(StringView path) const;

            /// The field exists and is fixed, but none of the program types is its type: say what it is
            String FieldOfAnotherType(StringView path, const TypeDesc* field) const;

            TypedResult CheckBareName(const ExprNode& node, Optional<ExprType> hint);

            /// A name beside an enum is an enumerator of it (case-sensitive; a level of the same name was taken first)
            TypedResult CheckEnumerator(const ExprNode& node, const ExprType& type);

            // Operands of one type

            /// The hint for the operand after one of type @p common: in `*` and `/` a literal beside a vector is the scalar the vector is scaled by
            static ExprType BesideHint(const ExprType& common, bool scalarBesideVector);

            /**
             * @brief Checks operands and returns their typed nodes in source order, whatever types they have
             *
             * The operands that read the context come first, then the other typed ones, then the subtrees of numbers alone, so a literal beside any of them takes its type; a
             * constant subtree beside no typed operand takes the hint, or float when it holds a float literal.
             */
            std::expected<ArenaVector<TypedNodeId>, ProgramError> CheckOperands(const ArenaVector<ExprNodeId>& operands, Optional<ExprType> hint, bool scalarBesideVector);

            /// The error at the first operand whose type is not the first one's
            std::expected<void, ProgramError> RequireSameType(const ArenaVector<ExprNodeId>& operands, const ArenaVector<TypedNodeId>& typed, const String& subject) const;

            /// Operands that must have one type: @p subject names the operator or function in a message
            std::expected<ArenaVector<TypedNodeId>, ProgramError> CheckSameType(const ArenaVector<ExprNodeId>& operands, Optional<ExprType> hint, const String& subject);

            std::unexpected<ProgramError> NotDefined(uint32_t column, const String& subject, ProgramOperation operation, const ExprType& type) const;

            /// `==`, `!=` and `select` of a registered type read its whole register: a type whose bytes do not say two values are equal has none of them
            std::expected<void, ProgramError> RequireEquality(uint32_t column, const String& subject, const ExprType& type) const;

            // Operators

            TypedResult CheckUnary(ExprNodeId id, Optional<ExprType> hint);

            TypedResult CheckBinary(ExprNodeId id, Optional<ExprType> hint);

            /// `+ - * / %`: two operands of one type, or a pair of `BE_PROGRAM_MIXED_ROWS` (`vec3 * float`), whose literal side is the scalar of the vector
            TypedResult CheckArithmetic(const ExprNode& node, Optional<ExprType> hint, const String& subject);

            // Functions

            TypedResult CheckCall(ExprNodeId id, Optional<ExprType> hint);

            /**
             * A call of an operation a game registered. The argument count picks the overloads; an argument is checked with the type of its parameter as the hint when the overloads
             * at that count agree on it (so a literal takes it and a bare name is an enumerator of it), without a hint otherwise; the types of the arguments then pick the overload.
             */
            TypedResult CheckDomainCall(const ExprNode& node, const Vector<DomainOperationId>& overloads);

            static String ArityMessage(const ExprNode& node, uint32_t arity);

            /// `size(list)` and the folds; a fold is told apart from the two-argument `min` and `max` by its arity before it gets here
            TypedResult CheckListFunction(const ExprNode& node, const ExprListFunction& function, Optional<ExprType> hint);

            /// What of the language @p name is already, empty when nothing: a level, a function or a type
            String ReservedNameProblem(StringView name) const;

            /// Why @p name cannot be the element of a loop, empty when it can: one name is one thing, so a loop variable never hides a level, a function, a type, a named formula or an
            /// outer variable
            String VariableNameProblem(StringView name) const;

            /**
             * `count(list, v, body)`, `any`, `all`, `sum`, `min`, `max`: @p v is the element of the list inside @p body, and nowhere else. The body of `count`, `any` and `all` is a `bool`; the body
             * of `sum`, `min` and `max` a number, and so is the result (its type). The loop number is the one of the order the checker meets the folds in, never the node's place, which comes after
             * the body's nodes.
             */
            TypedResult CheckFold(const ExprNode& node, const ExprListFunction& function, Optional<ExprType> hint);

            /// The first argument of a list function: a list, or the error that says what it is instead
            ReferenceResult RequireList(ExprNodeId source, const String& subject);

            /// The index of `at` or `ByLevel`: an `int`, with a hint to convert a number of another type
            TypedResult CheckTableIndex(ExprNodeId indexSource, const String& subject);

            /**
             * `at(i, e0, e1, ...)`: an `int` index and at least one entry, every entry of one type. That type is the hint (the operand beside the table, else the type the field
             * expects) or, with none, the one of the first typed entry; a literal entry takes it as a literal does anywhere. Whether an entry is a constant is the lowering's to say.
             */
            TypedResult CheckTable(const ExprNode& node, Optional<ExprType> hint);

            /// A number of a named table as the register image of @p type; the message says what is wrong with it, for the entry @p index of table @p name
            static std::expected<RegisterImage, String> NamedTableEntry(StringView name, size_t index, double value, ProgramType type);

            /**
             * `ByLevel('Name', i)`: entry `i` (an `int`, 0-based, clamped to the ends) of the table the provider has under that name. The result has the type of the operand beside it or
             * of the field when that is a number, else `double`; the entries are copied into constant nodes, so what follows is an inline table.
             */
            TypedResult CheckNamedTable(const ExprNode& node, Optional<ExprType> hint);

            /// `vec3(a, b, c)`: one argument per component, each of the component's type; a literal takes it
            TypedResult CheckPack(const ExprNode& node, const ExprFunction& function, const ArenaVector<ExprNodeId>& arguments, const String& subject);

            /// `lerp(a, b, t)`: two values of one type and the weight, a float (the type itself for a float or a double); `t` is not clamped, a `quat` is blended by `Slerp`
            TypedResult CheckBlend(const ExprNode& node, const ArenaVector<ExprNodeId>& arguments, Optional<ExprType> hint, const String& subject);

            TypedResult CheckSelect(const ExprNode& node, const ArenaVector<ExprNodeId>& arguments, Optional<ExprType> hint, const String& subject);

            /// A literal argument is converted from what it spells: an integer literal as the target type, a float literal as a double, so `double(0.1)` is exact
            TypedResult CheckConversion(const ExprNode& node, const ExprFunction& function, ExprNodeId argument);

            const ExprAst& _ast;
            const ContextDecl& _declaration;
            const CompileOptions& _options;
            CheckState& _state;
            TypedExpr& _out;
            ArenaVector<bool> _hasName;
            ArenaVector<LoopScope> _scopes;
        };

    }  // namespace ExprImpl

}  // namespace BECore
