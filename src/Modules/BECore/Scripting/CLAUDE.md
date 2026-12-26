# Scripting: reflected objects for a script language

`IScriptHost` is what a script binding is written against; `ScriptHost` is its one implementation, over `TypeRegistry`, the `ControlRoots` of the control API and the by-name layer of `Reflection/`. It knows no language: a binding turns its values into `ScriptValue` and back and holds no reflection code. Everything a script gives (name, path, value, handle) is data: a `ScriptError` (the names of `PropertyErrorCode`, `CallStatus` and `EventByNameStatus`, then the host's own), never an assert, nothing interned. Main thread, synchronous.

## Values

`ScriptValue`: bool, `int64_t`, `uint64_t`, `double`, `StringView`, the math types of `Reflection/MathTypes.h`, `ScriptHandle`, `NodeId` (a node), `ScriptTable`, or `monostate` (no value). A new alternative goes at the end, as the fuzz seeds hold indices. A field of a type that `MathTypeOf` answers for (`PhysicsVec3` too) is one of those math values. The double twins (`Vec2d`, `Vec3d`, `Vec4d`, `Quatd`) are math values of their own, never converted to or from the float ones; `Mat4d` is none, as `Mat4` is none. A `StringView` result views the object's field or a `String` the host reuses, so **it is valid until the next call of the host**: a binding copies it at once. An enum is its name.

A struct or a list is a `ScriptTable`: a number of the binding's own, which `IScriptValues` reads inside one `Call` and which means nothing outside it. A node and a component cross through `IScriptLinks`, set on the host (`SetLinks`): the nodes a script may reach, and the handles it gets for components.

A UI colour (`UIColor`) is no math value, since it holds a theme token too: it crosses whole as `ScriptColor`, at any path, an element of a list included. A read gives a token's channels in the current theme, whatever was last drawn. A write takes a `ScriptColor` (a token wins over the channels) or any text of a colour attribute (`UIText::ParseColorRef`) and resolves a token at once; a token name the pool does not hold yet is interned only where interning is allowed, under the budget of "Reads and writes". A plain `Color` is a math value and takes neither.

## Handles and lifetimes

A `ScriptHandle` is a slot and a generation; no address leaves the host, and a released slot moves its generation on, so an old handle is `stale_handle` and never another object.

| Handle | From | The object is |
|--------|------|---------------|
| root | `Root(name)`, the same name gives the same handle | what the root resolves to at **each** access: a restarted app is the new app |
| attached | `Attach(TypedRef)` by the C++ owner of the object | the given one; the owner calls `Detach` before it dies |
| followed | `Follow(IScriptObject)`, for an object that may die while a script holds it | what `Resolve()` gives at each access; empty is `stale_handle`. The host keeps the reference until `Detach` |
| child | `Child(parent, path)`, or a `Get` of an object held by value | found under the parent at each access, again by path when the parent's object is of another type |

`Detach` releases the handle and every child under it. Only fields held by value lead to a child (`ResolveObject`): a list element or a pointee has an address that moves or dies, so it has no handle. `const`, `readonly` and `hidden` met on the way to a child hold for every access through it.

## Reads and writes

- A property is resolved once per (type, path) into a `CompiledPath`; `ScriptPropertyId` is its index and works on the type it was resolved for and on types derived from it (`type_mismatch` on another). The cache is bounded (`kMaxCachedProperties`) because a script makes path texts without end; past it `ResolveProperty` is `too_many_paths` and the path forms compile on each call.
- A member of a math value (`position.x`) has no fixed part: it has no id, and the path forms reach it through `GetProperty` / `SetProperty` on the handle's object.
- A write follows `SetProperty`: the same conversions, `range`, codes, and a refused one changes nothing. **The `const`, `readonly` and `hidden` check of the whole way comes first**, because what the write continues with (`SetProperty` on an embedded object) does not see the attributes above that object. Keep any new way of writing behind it.
- A math value is written whole and only to a field held by value (`range` applies to each component): behind a list, a map or an optional it is refused as a read of the path is.
- A number or a `Vec3` written to a `Quat` field is a turn in degrees (`ScriptTurn.h`): a number about Z, a `Vec3` as the three angles of `Quat::FromEuler`. A method parameter and a `Quatd` take no degrees.
- A `PoolString` is written only when the root, the attach or the follow allows interning. Even then the pool never frees, so a host counts the bytes of the texts its writes and method arguments **newly** intern and past `kMaxInternedBytes` refuses with `limit_exceeded`, nothing written or called. A text already in the pool and a `String` field cost nothing. A binding that itself makes a `PoolString` of a script's text, such as the name of a new node, takes it through `ScriptHost::InternName`, on the same budget.
- The host writes by reflection and calls no hook. A followed object is told (`OnWritten`) of each accepted write through its handle or a child, with the name of its own field the way went through, so that it can redo what depends on the field. A refused write and a `Call` tell it nothing. The host holds the object for the access, so the hook, or a method called through the handle, may `Detach` it.

## Calls

`Call` is `CallMethod` with two adapters that live here, so a binding writes none: `ScriptArgumentReader` (parameter `i` is `arguments[i]`, read by its declared name) and `ScriptResultWriter`. **A refused call never runs the method**, and everything that can refuse is checked before it:

- **What crosses** (`ScriptShapeOf`, a walk of the whole type graph, kept per method): bools, numbers, `NodeId`, texts, enums by name, math values, links, and structs (a `BE_CLASS` the registry knows), lists and `Optional`s of these. A map, a variant, a pair, a pointer or an opaque type that is no math value, however deep, makes the method `unsupported_type`, and so does a result with a `const` link pointee: what a script holds may change what it names. A method that needs what the call was not given (`IScriptValues` for a struct or list parameter, an `ISerializer` for such a result, links) is `unsupported_type` too;
- a non-const method through a `hidden` or `readonly` handle is `hidden` / `read_only`, on a const object `const_object`; a `PoolString` anywhere in the parameters without interning allowed is `interning`, as in the control API;
- numbers follow `SetProperty`; more arguments than parameters, a missing one that is no `Optional`, another kind of value or a math value of another type are `bad_arguments`, with the path of the value in the message. `monostate` leaves an `Optional` out;
- **Structs and lists** are read by the field types of the registry. A missing field keeps the C++ default (an `Optional` one is empty), a key that is no field refuses the call, an element that is no table is read as the struct's `value`, an empty element is refused, not skipped;
- **A script makes these tables**, and one may hold itself or be named a thousand times, so the depth, the elements of all lists and the bytes of all texts of one call are bounded (`ScriptArgumentReader`);
- **Links:** a node the links do not find, a handle that is stale or no component of the wanted class, and a `readonly`, `hidden` or const object for a pointee that is not `const` are `bad_arguments`. A `NodeId` is a number that may outlive its node and is taken as it is.

**Results:** a scalar, a text, an enum or a math value is the `ScriptValue`; a node or `NodeId` is a `NodeId`, a component what `HandOutComponent` gives. A struct or a list is written to the binding's `ISerializer` under `result`, links through its link hooks, and `Call` gives `monostate`. So do a `void` method, an empty `Optional` and a link to nothing a script may reach.

A method may call back into the host: reader and writer are of one call, and the shared text buffer is written only after the method returned.

## Events

`Subscribe` is `EventSubscriptions::Subscribe` for the object of a handle, here because no address leaves the host. A `readonly` or const object is `const_object`, a `hidden` handle `hidden`. The binding owns the `EventSubscriptions`; a subscription lasts as long as the object's member does, whatever happens to the handle. Global events need no host.

## Script fields

`ScriptFields.h` holds what a script declares (`ScriptFieldSchema`, ordered, shared by all that use the script and updated in place) and what one owner keeps (`ScriptFieldValues`). No language is in it: a binding reads the declarations.

- **Types** are `number`, `boolean`, `string`, `vector`, `color`, `node`, `nodes` and `choice`. A node value is a reference text (`Scene/CLAUDE.md`, "Object references"), empty for no link; a node list holds its texts in `items`; a choice is the text of an option. A node field and each element of a list are visited as hard node references (`VisitReference`), so whatever serves a `NodeRef` serves them, and a choice as an enum over its options, so an unknown name is refused. A reference text goes into the pool at a visit, as content.
- **Only what somebody wrote is stored**, as a list of `{name, type, value, items}` with the value as text, so a changed default reaches every owner that did not override it, and a file holds nothing for an empty list. An entry with no `type` takes the declared one.
- **A link is ids, not names** (`Scene/CLAUDE.md`, "Object references"): a rename or a new parent in the same scope keeps it, a move into or out of an instance can break it. A copy of a subtree (`DuplicateNode`, `CopyNode`) points the links into it at the copy and keeps the outer ones; a copy of the target alone leaves them. A link written in a node file resolves inside each instance. A removed target leaves the text, so the undo of the removal restores the link.
- **An unset or broken link is said** by the owner's `warning` and by `content_validate`, a broken one by the load log too (`ScriptComponent.values.<field>`). A link left empty on purpose is declared `optional`, which silences that case alone. `declared` has per link the `targets` it names now. A link of an unused `node` or `nodes` entry is a dormant reference: a copy repoints it, so that a script that is missing for a while, or renamed a field, loses nothing, and no check reports it.
- **A change of the script never converts or drops an entry.** One that is undeclared, of another type, with a text that does not read or is out of bounds, or a second one of a field, is unused: the default applies, it survives loads and saves, and only a removal takes it away. A write of a retyped field adds an entry ahead of it, so that the new value still wins when the old one fits again.
- **The `declared` report** carries `min`, `max`, `tooltip` and `optional` of a declaration that has them, so a client needs not read the script for the limits.
- **By path** every declared field is a member of the values (`values.speed`, `values.tint.r`) with its effective value and its bounds; a read stores nothing. A colour also crosses whole as a `UIColor`: a theme token is stored as the channels it has at the write, and a whole write of the colour in effect stores nothing. The unused entries are `values.unused`, read-only and taking removals only; no field may be named `unused`. With no schema a visit presents no member at all: `scene_put` compares the read-only values of two objects that never had one.
- **A load keeps the schema**, a `FieldDesc::load` (undo, an override) too: it moves a value with none in, and the move leaves the one held.
- **Reports of an owner** (`ScriptFieldList`, `ScriptFieldWarnings`) are fields that point at its values and its component, whose node the links are read from, and are made at each read.
- A schema is not updated during a property visit, which holds its names and tooltips.

Tests: `tests/BECore/ScriptFieldsTest.cpp`, links in a scene `ScriptLinkTest.cpp`.

## Allocations

After the first use of a path, `Get` and `Set` of a bool, a number or a math value on a fixed path (by id and by path text) allocate nothing, through a child handle too; so does `Call` of a method with scalar or math arguments and result, or with a struct of such fields. Error texts, texts written, members of math values and paths behind a list or an optional may allocate.

Tests: `tests/BECore/ScriptHostTest.cpp`, `ScriptCallTest.cpp` (types in `ScriptTestTypes.h`) and `ScriptCallTablesTest.cpp` (structs, lists and links); the allocation cases count in `macos-profile` only.
