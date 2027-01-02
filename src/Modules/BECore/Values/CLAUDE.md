# Values: data that is a literal or a read of a context

`Value<T>` (`Value.h`) is a field type for content: `damage="12"` is a literal, `<damage from="caster.attack"/>` reads the field `attack` of an object an app put into a context. An app changes a field from `int32_t` to `Value<int32_t>` and its content keeps loading. `T` is a `ValueType` (`ValueType.h`): a number, a bool, an enum, a `PoolString`, or a small trivially copyable object (`Vec3`, an app's own `Point`). Nothing that owns memory is one (a `String`, a list): a slot of it is not a plain read.

## Kinds

`ValueKind`: `Const` (the literal), `Slot` (a field of a context object), `Program` (a compiled formula: `Programs/CLAUDE.md`). The literal is a plain member beside the slot, not a union, so every `Value` is a valid literal of its type; a `Value` stays trivially copyable.

`Get(context)` returns a reference into the literal or the context object: copy out what must outlive the object. A formula has no object to point into, so **write `Evaluate` where the kind is not known**: it returns `T` by value for every kind (a `Program` runs its generated function when one is bound, else the interpreter, `Programs/Native/CLAUDE.md`). Why a value is what it is (the tree of a program's run) is `Explain/CLAUDE.md`.

## Context

`Context` (`Context.h`) holds one pointer per level, each to a reflected object of the type `ContextDecl` gives that level. Nothing is copied into it: the app writes its plain fields and a value reads them where they are. The objects and the declaration outlive the context. A null level is an `ASSERT` in `Get`, not a branch.

## Paths and linking

A path is `level.property.path` (`caster.position.x`), turned into a level and an offset once, at load. It must be **fully fixed**: a list element, map value, optional or pointee needs the live object and is refused (`not_fixed`). The field's type must be the type asked for under `SameType`: no numeric conversion (an `int` field into `Value<float>` is refused), because a conversion is a cost on the common path and a hidden rule in data. A refusal is a `LinkError`. A formula reads a list of an object through `LinkList` and `LinkElementField`; the loop is the machine of `Programs/Lists/`.

`SameType` can tell `Vec2` from `Vec3` or `Rect` from `Vec4` only because an `Opaque` descriptor carries the size and a hash of the type's name (`Reflection/CLAUDE.md`, `TypeDesc`). Without that identity any opaque field would link as any opaque value and `Get` would read the wrong bytes.

## Loading

The forms are the doc comment of `Ser::DataAccessor<Value<T>>` (`ValueAccessor.h`). `expr` is a formula, compiled against the declaration of the scope as `from` is linked. A formula of constants only needs a declared context too, and may read by name the document's `<formulas>` (`Formulas/CLAUDE.md`). One that folds to a constant or to one field loads and saves as that `Const` or `Slot`; a real program saves its text as written.

- **Keys.** `kind`, `from`, `value`, `expr` and `tree` are reserved: an object type used as a `Value<T>` literal cannot have an attribute of one of these names. At most one of `from`, `value`, `expr` and `tree` may be there. `kind` (`Const`, `Slot`, `Program`) is optional and no writer emits it.
- **A tree of node classes** (`<damage><tree type="CalcBinary" op="Mul">...</tree></damage>`, `Nodes/CLAUDE.md`) is the same formula: it is built into the text it prints, compiled as `expr` is and saved as `expr`. An error of the tree is reported under `tree` with the node path, one of the checker with its column in the **printed** text and that text after it. There are no node classes for an app's operations.
- **Types.** A program computes the types `Programs/CLAUDE.md` lists **and every type an app registered** (`ProgramDomain`, `Programs/Domain/CLAUDE.md`; the registry is filled before the content loads). `Rect` and an unregistered type keep `Const` and `Slot`. `expr` is read before the literal of an object type, so `<aim expr="caster.velocity * 2"/>` is a formula, never a literal with a stray key.
- **No migration step and no `kContentVersion` bump is needed to turn a field into a `Value`**: a scalar `Const` saves as the plain attribute.
- **Errors.** A formula's error is reported under the field's `expr` as `column N: <message>` and ends with the document name. The reader cuts a long report, so the column comes first and a long message is shortened to keep the name. A load that fails leaves the field as it was.
- **Schema.** A `Value` field is kind `value` with `T` as `element` (`tools/schema/CLAUDE.md`).

`ValueLinkScope` (RAII) says which `ContextDecl` a load is linked against. It is a stack **per thread**: the accessor has no parameter to carry a declaration through the generated code, and two threads loading at once must never see each other's context. The declaration in force is that of the **innermost scope that has one**: an empty scope inside a caller's does not hide the caller's, a `<context>` shadows it for the rest of that document. `MakeFromConfig` opens a scope named after the config (`Config/CLAUDE.md`); any other loader of a document with values opens its own.

## Named tables

`ByLevel('FireballDamage', ability.level)` reads a table of numbers the app supplies: `IValueTables` (`ValueTables.h`; `ValueTableSet` keeps tables in memory) given to the scope (`ValueLinkScope::UseTables`, found innermost first and per thread as the declaration is), or `CompileOptions::tables` outside a document. **The entries are copied into the program while the formula loads**, so the provider may die and a table that changes later changes no program: reload the content. The index is plain and 0-based (`ability.level - 1` for a table whose first entry is level 1) and clamps to the ends. The result is a number: `int`, `int64`, `float` or `double`, the type beside it or of the field, else `double`; an integer type needs whole numbers in range. Another type is for `at(i, ...)`.

## Formulas outside a file

Code without a document uses `CompileValue<T>(text, declaration, options)` (`Programs/ProgramCompiler.h`, includable alone). It is for load time (it allocates and adds to the pool), and the declaration is always explicit.

## The `<context>` element

A reflected document type that declares a context has a field `ContextDecl context;` **before** its `Value` fields: a generated `Deserialize` reads fields in declaration order, and a `from` read before the declaration is the "no context is declared" error. List form, read and written by every format: `<context><level name="caster" type="UnitStats"/>...</context>`. Shorthand, text formats only: `<context caster="UnitStats" cast="CastInfo"/>`, each attribute a level in document order, before the `level` children. `Save` writes the list form.

A load that fails (a second `<context>` in one scope is one) leaves the field and **installs nothing**. An empty `<context/>` is not a refusal: it declares no level, so it shadows the declaration around it (every `from` after it is refused) and closes the scope to a later `<context>`. It is how a document says it reads no context. The scope keeps its own copy of the declaration, because the document object may move.

## Versions

`Context::Set(level, object, const uint64_t* version)`: the owner of the object bumps `*version` in each mutator; no pointer is version 0. `Value<T>::Reads()` and `ValueDependencies` give the mask of the levels a value or a set of values reads. `Context::VersionKey(mask)` folds, per level, the counter's value, the count of `Set` calls and the addresses of the object and of the counter into one `uint64_t`: it differs after any one counter moved or a level was given another object or counter, and means nothing else (compare for equality only). A context rebuilt each frame over the same objects and counters gives the same key; an object freed and another built at the same address with a counter at the same address and value is the owner's trap (it bumps the counter when it replaces an object). `IsVersioned(mask)` is true when every level of the mask has an object and a counter. **A counter must only grow**, or a change can be folded back to an earlier key. Versions are per level, not per field.

## Cache

`CachedValue<T>` (`CachedValue.h`; a class of its own, so `Value<T>` stays trivially copyable) keeps the last result of a `Program` with a stamp of the levels it reads (the parts `VersionKey` folds, compared raw, so there is no false hit); a context rebuilt each frame over the same objects and counters hits. A result that is not a `ValueType`, or comes from several values and C++, is a `Derived` (`Derived/CLAUDE.md`). It caches only when `Context::IsVersioned(Reads())`: a program that reads a level with no counter runs on every call (`Computations()` shows it); one with no `Reads()` runs once until `Invalidate` / `Reset`. Not thread-safe, not a field type (nothing is saved): the code that evaluates a content `Value<T>` owns the `CachedValue`.

Use it for heavy formulas (`Vec3` and up, tables, long expressions, list loops) and for a result that drives an expensive rebuild (UI text, a layout). A formula of a few scalar operations (`formula_program` of "Benchmark") gains little, one over many levels pays a compare each, and one whose inputs move every call only adds the stamp: do not put a cache on every formula by habit.

## Benchmark

`tests/BECore/ValueBenchTest.cpp` times `Get`, a formula as C++ (`formula_plain`), as a tree of virtual nodes, in the interpreter (`formula_program`) and as generated code, an app's registered type, list loops and scripts; `BE_VALUE_BENCH=<n>` prints. The numbers of a machine are the `value-get` set of `.claude/rules/perf-project.md`. What holds, as rough Release ratios:

- **The interpreter is slower than a tree of virtual nodes** on a formula of five operations (about 2 times the tree, about 15 times plain C++). Even one instruction is dear: the cost is in entering `Run` and in the copies through the registers, not in the instructions, and fusion helps only the shapes it knows (`slot * k + b`).
- Generated code (`Programs/Native/CLAUDE.md`) is about 3.5 to 7 times faster than the interpreter and costs about 2 to 4 times plain C++. The look for a bound function in `Evaluate` is not free on the interpreter's path.
- **A formula over a registered type is not as fast as hand-written C++, not even as generated code**: each operation is an indirect call over register images, which the compiler cannot inline because the app registers at run time. A toy mask formula is about 22 times plain C++ in the interpreter and 10 times as generated code.
- In a list loop the interpreter is about 40 times a vectorised plain loop per element, generated code 5 to 9 times. A script costs about 10 times the same C++.

Use a program for data that is content and a formula the app cannot compile in; do not put one in a loop that runs per cell. A formula over many cells is a block program (`Programs/Blocks/CLAUDE.md`), whose cost of entry is paid once a block, and a rule the app knows as it compiles is C++ called once.

## Calculation sheets

A project's calculation with units and limits is a sheet (`Sheet/CLAUDE.md`), computed in `double` with no context; its units and the dimension check of a formula are `Units/CLAUDE.md`, and a formula as a typeset equation is `Notation/CLAUDE.md`.

## Scripts

`Effects/CLAUDE.md`: a **script** is statements that store into fields of writable levels (`Context::SetMutable`), branch and `emit` host commands, compiled with the formulas' own type rules (`EffectScript`). Formulas stay pure.

## Not here

A file format for named tables (the app supplies a provider). Units in a `Value` formula: only a sheet checks them. A screen's derived texts, lists and layouts are `Derived` (`Derived/CLAUDE.md`). No scene loader of the engine opens a scope, so a `Value` field in a component of a scene or node file needs the entry that wires them. Reading or writing a `Value` field by name through the control API treats it as an opaque value, not a leaf.
