# Reflection: the type registry

How the serializers and the generator work: `.claude/rules/reflection-module.md`. This file is what a running program can ask of the reflection by name. Comparing and patching objects: `Diff/CLAUDE.md`.

## TypeDesc, TypeInfo, TypeRegistry

- **`TypeDesc`** (`TypeDesc.h`) is a value type as data. `DescribeType<T>()` is built from the types `Ser::DataAccessor` knows, so a new accessor shape adds its shape here too. A type with an accessor but no `Serialize` (`UIEdges`, `UIColor`) is `Opaque`, told apart by size and a hash of the compiler's spelling. A type derived from a math type is its own `Opaque` type; it is that math value to `MathTypeOf` (scripts, the schema) only when it says `using MathBase = <the math type>;` (`PhysicsVec3`), never by deriving alone. Compare with `SameType`, never by address. An object type is named by hash only, so a recursive type is no recursion. `interns` marks a `PoolString`, so a guard can refuse what grows the pool.
- **References** (`ObjectRef.h`) are `String`-kind values with `interns`, told from a plain text by `referenceTarget` and `softReference`, with `objectMeta` of the class a component or asset reference names. No kind of their own, so every reader of a `PoolString` field by offset or by path keeps working; that is why the text is the first member of a standard-layout value. The class a reference names may be incomplete where the field is declared, never where it is reflected (`static_assert`).
- **`NodeId`** (`NodeId.h`) is a `UInt64`-kind value told by `TypeDesc::nodeId`, so every reader by offset takes it as its number; a script gets a node value (`Events/CLAUDE.md`, "The node of an event").
- **`TypeInfo`** (`TypeInfo.h`) holds a type's **own** fields and methods; `FieldDesc::load` replaces the value (moved in only without errors, so a missing key empties an `Optional`) and is null for a type never read back (`IsWriteOnlyValue`: `TextView`, a report a component makes at each read).
- **Event members** (`BE_EVENT_FIELD ObjectEvent<Payload> _clicked;`) are events of one object, no serialized field. The payload is held by **hash** and resolved at the call, because it registers in its own unit; it need not be an `EventBase`, so `kClientEmittable` sits on the member. **The owner may die inside a handler of its own dispatch** (`Publish` then returns, touching nothing), so a handler may delete its button. By name: `Events/CLAUDE.md`, "By name".
- **`TypeRegistry`** finds a type by name or hash, walks its chain and makes objects. A factory base's element name comes from the fields that hold its pointers (`FactoryTraits<Base>` is visible only there), so a base no field holds has none.

## Rules

- **Registration is static initialization only.** Each `.gen.hpp` registers from an anonymous namespace, so a library must be linked whole. `Find` during static initialization and `Register` after the first read are unsupported: the order across translation units is undefined, which is also why the parent is resolved at the first query.
- **A name is the simple class name.** Two classes of one name in different namespaces collide: the second is refused and logged (`RefusedCount()`), because `ASSERT` compiles out in Release. Give test types distinct names.
- **A lookup never interns** (`Find(StringView)`): client text must not grow the `PoolString` table, which never frees.
- **Error texts are `String`**, never pool entries, and a `PoolString` value over `ReaderLimits::kMaxPoolStringBytes` is an error, not interned (every reader calls `AcceptPoolStringLength` before `Intern`): a bad value is data.
- **The parent is the first base only**, when it has `BE_CLASS`; a reflected base behind an unreflected one is not in the chain. **Non-virtual bases only**: a virtual base has no fixed offset, and its registration crashes at start-up.
- **An enum map key** is its name in a file, as an enum value is. An entry under a name the enum lacks is left out with a finding, so with diagnostics off (a save) a removed enumerator takes its entries along in silence. A diff takes such a map whole.
- **Offsets** come from a member pointer on a dummy address, formally undefined behaviour; `FieldDesc::address` is the defined twin. Only code that needs speed reads the offset.
- **`create`** exists for a non-abstract type of an `AbstractFactory`. `OwnedObject` holds the **derived** address; `CreateAs<Base>` moves to the `Base` subobject and refuses a type not derived from it.
- **`TypedRef`** is the address of the **most derived** object (so registry offsets apply as they are) and owns nothing; do not keep it. `TypedRef::Of` is empty for an unregistered type.
- **Property paths** (`PropertyPath.h`: `a.b[2].c`, `a["text key"]`) use serialized names, `[3]` also being an integer map key. A bad path is a `PropertyErrorCode` (the wire names of the control protocol), never an assert. A `not_found` also names where the member lies in structs further down, because a type may save flat what its path nests; never through a list, map or pointer list, which would pick an element for the client.
- **`GetProperty` / `SetProperty`** (`PropertyAccess.h`) read and write one **leaf** (number, bool, text, an enum as its name); out of range is refused, never wrapped, and a `double` for an integer is refused even when whole. `readonly` and `hidden` refuse a write (`hidden` reads), `range` is checked. A write adds or removes no element and engages no `Optional`; a refused one changes nothing. A `PoolString` field refuses with `interning` unless `SetOptions::allowInterning`: whoever turns it on owns the limit on the text.
- **Whole values by path:** `AccessValue` gives the object of one type that a path ends at (a script's `UIColor`), followed and refused as a leaf is. It takes the value in `VisitCustom`, so only a type the dispatch offers there (a reflected enum or a compound) can be asked for.
- **References by path:** `FindWritableReference` tells that a path ends at a node or component reference, refused as a write is, for a caller that has to make the text first (`scene_set`); by `GetProperty` it is a text like any other.
- **Lists by path:** `InsertListElement` / `RemoveListElement` resize only the sequence the path **ends at**, under the refusals of a write, and never intern. A factory list needs the class name of the new element; one whose objects read more of their element (`Initialize(IDeserializer&)`) takes none (`read_only`). A removed **object** can be restored (`RestoreListElement`); a value list is undone by saving its field. A sealed list has no path to an element.
- **Compiled paths** (`CompiledPath.h`) resolve the by-value part once. `WriteCompiled` checks `readonly` / `hidden` of the whole way first, because the embedded object it continues on does not see them. `ResolveObject` reaches only objects held by value: it never follows a pointer, container, optional or variant (the visitor has no hook for a pointee's dynamic type).
- **`callable`** is decided at compile time (loadable parameters, a `void` or savable result, no intrusive pointer: a call makes and hands back no objects); a method that fails is listed without `invoke`, never a compile error. `CallMethod` is for a name known at run time and runs the method only when every argument read cleanly, so a failed call never changes the object. `InvokeMethod` is for a name known at compile time, `MethodDesc::invokeValues` for code that checked its values against `params` when it linked.
- **A loader of both shapes** uses `IDeserializer::AttributeNames` (XML only) and `IsScalarMember` (JSON only, so `Value<T>` reads `"damage": 12` without a `BeginObject`).

## Reflection methods

The control API over this module (`Control/ReflectionControl`) reaches only objects under a **root** (`ControlRoots`; `app` is the active `IApp`, resolved per call), never a service, a widget or the renderer; `root`, `path` and `method` are never interned.

- `get_property` / `set_property` take a leaf; a write answers with the value read back and uses the root's `allowInterning`.
- `call_method` reads `arguments` strictly; an object `result` is written by `JsonStreamSerializer`, so its members come in declaration order, not sorted.
- `schema` needs no root and answers the whole registry ("Schema export"). `list_types` and `describe_type` answer in tiers, so a client reads a few hundred bytes before kilobytes, and refuse a member they do not take. Without `base` or `query`, `list_types` is a summary per factory base. Field help in `describe_type` comes from `ControlService::SetFieldHelp`, set by the Scene Editor: none in the Play mode. Its `example` is not of the registry: `Scene/SceneEntryExample.h` makes it as a snapshot writes a new object, and leaves out one that would not load back.
- `subscribe_event` / `emit_event` (`Control/EventControl.h`) address a global event by type name, or an object's event by `{root, path}` whose last segment is the member. A subscribe is a read, so `read_only` / `hidden` refuse only an emit. A client emits only a `kClientEmittable` payload, checked before `fields` is read. The push of an object's event is `object_event {root, path, event, data}`.
- **Interning:** `allowInterning` of a root is off by default: a write to a `PoolString` field is `interning`, and so is a call of a method with a `PoolString` anywhere in its parameters, decided before the arguments are read.
- **Codes:** `invalid_params`, `unknown_root`, `no_object` (the root has none now), `unknown_type`, the `PropertyErrorCode` names, and for a call `unknown_function` (`CallStatus::unknown_method`, renamed so it is not read as the control method), `not_callable`, `const_object`, `bad_arguments`, `interning`. Messages cut client text.

## JSON shapes of the reflection pair

`JsonStreamSerializer` and `JsonDeserializer` (`Control/`) are one format (`Control/CLAUDE.md`).

- An attribute and a child are one member. An array is a member array of objects; an element that holds only `value` is that scalar (`[1,2,3]`), and the reader takes both. A map is `[{key, value}]`, a variant `{index, value}` (`monostate`: the index alone). A factory element carries `type` and `enabled` when the base has `FactoryTraits` or the derived type registered in its `AbstractFactory` (`IComponent`), so a `SceneNode` round-trips.
- Integers are exact (`uint64_t` too), a `float` is the shortest text that reads back, a non-finite number is `null`, which the reader refuses.
- The reader is always strict (`3.0` is no integer). A refusal is an error under the field's path and keeps the target; a missing key is none; an unknown key is a finding only under diagnostics. Limits: `ReaderLimits.h`; `Load` bounds size and nesting itself (`.claude/rules/json-tape.md`).

**The generated writer.** `WriteJson(JsonWriter&)` of every `BE_CLASS` and `BE_EVENT` writes what `Serialize` saves, keys sorted, with no tree built and no `null` (an empty `Optional` writes no member). With a reflected parent a class merges the sorted keys and the child wins a shared one; an event saves its parent's fields first, and the first write of a shared key stays. Field types not written natively are bridged through `JsonStreamSerializer` (the same bytes, allocating; the list is in `Control/JsonWriteReflect.h`); a new `Math` type needs an overload in `JsonWriteMath.h`. A foreign JSON value is the leaf `JsonPayload`, which has no `Serialize` form, so a struct that holds one is for `WriteJson` only.

## Load allocations

- An array loader reserves from the `count` of `BeginArray`: an upper bound for a factory array, never past a fixed container's capacity; a hand-written loop reserves too.
- The XML, JSON and binary readers allocate nothing per element, field or name (JSON's second `Load` of the same shape allocates nothing), so the target's containers must keep their capacity.
- `BinarySerializer` keeps its tables in its own `LinearArena`, so it has no move.

## Schema export

`SchemaExport.h` fills the structs of `Control/SchemaAnswers.h` (their members are the keys), pure over a `TypeRegistry`; it serves `schema`, the list and describe tiers, `tools/schema` and the script guide. Lists are sorted by name (fields and parameters keep their order), so the text does not depend on link order. No hash is written: a JSON number above 2^53 is not safe. A type entry holds its **own** fields, the chain being by `parent`. A reference stays kind `string`, so `tools/schema` reads it as text; `reference` and `soft` say what it is. An enum has no name in the registry, so its values are inline in its `type`; a math type is `opaque` with its name in `object` (`SchemaMathNameOf`: the `MathType` name, or `Mat4d`, which is no `MathType`: scripts cannot hold it) and the names a path reaches its parts by in `members` (`MathMemberNames`; none for `Mat4d`).

## Answers on the scratch arena

A control answer struct is made, written and dropped by one thread inside one call. `ControlService` opens a `ScratchScope` around every handler, every `done` of a deferred call, `Publish` and the envelope writers, so the reply returns its memory and a repeated one allocates nothing. A room server thread has the same arena and no frame.

- **Lifetime:** the struct is a local of the handler or of `done`. A lambda handed to `DeferFrames` runs outside the scope: it captures heap data and builds the struct inside `done`. Never make an answer a `static`, a member or a field of a pooled object: a default-constructed arena container binds to the thread's arena when it is made.
- **Field types:** `ArenaString`, `Optional<ArenaString>` and `ArenaVector<T>` have the descriptor and bytes of `String` / `Vector` but do not convert from `String`. `reserve` an `ArenaVector` from the known count: a doubling one leaves every old block in the arena.
- **`PoolString`** where the data already is one; **`TextView`** where the text outlives the write elsewhere (a registry's name, the request text, the room wire structs). It is never read back, so no path of a root may reach it; a text the handler makes is an `ArenaString`. A bare `StringView` is no field type.
- **Stays on the heap:** a text the handler moves in (a screenshot's base64), the schema's `IntrusivePtr` nodes, `ControlError` and the ArtGen answers (they outlive the reply). A saved or content type keeps its `String`s.
