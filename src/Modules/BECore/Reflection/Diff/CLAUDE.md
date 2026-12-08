# Reflection/Diff: comparing reflected objects

## Equality and hash (`ReflectedCompare.h`)

`ReflectedEquals(a, b)` and `ReflectedHash(x)` take any registered `BE_CLASS` / `BE_EVENT` object, by `TypedRef` or by reference (the dynamic type through a base reference), from a `.cpp` that does not include its `.gen.hpp`. `BE_REFLECTED_EQUALITY(Name)` in a class body gives it `operator==`; it is opt-in, because many classes compare their own way or by identity.

**An object is its type's name and what `Serialize` writes.** Equality compares the canonical bytes (`CanonicalSerializer`), never two hashes. So:

- a member with no `BE_REFLECT_FIELD` is invisible; `hidden` and `readonly` fields are state and count;
- `-0.0` equals `+0.0` and NaN equals NaN. A float that a hand-written accessor writes as **text** (`UIEdges`, a UI length) is compared as that text;
- null elements of a resizable pointer list are not written, so `[a, null]` equals `[a]`;
- a pointee's type counts where the file names it (`type`); behind a pointer whose accessor writes none, two derived types with the same fields are equal, as a load would make them.

**The hash is a stored value:** equal on every platform, compiler and build. It changes with a type name, a field's name or place in the order, the width of a field, a value, and with the encoding itself; not with offsets, attributes or the compiler. That holds as long as every `Serialize` and accessor writes in an order the values decide: the hash maps save their keys sorted (`PoolString` keys by text), an `eastl::map` saves in its comparator's order (so the comparator compares values, never addresses), and a hand-written `Save` never walks an unordered container.

## Leaving default fields out (`ChangedFields.h`)

`SaveNonDefaultFields(serializer, x)` writes what `Serialize` writes minus the fields that save as those of a default-made object of the dynamic type; any serializer. `SaveChangedFields` takes the base from the caller and refuses another dynamic type. A struct held by value (`ValueShape::Object` of `FieldDesc::access`) that differs is pruned member by member against what the **owner's** default holds there; everything else (containers, pointees, pairs, variants, `Value<T>`) is written whole. Always written: a `required` field, an `Optional` (a load that finds no key empties it) and a field of an opaque type (`UIColor`, the flat styles: such an accessor may change the target without its key).

- **The load goes into a default-made object** (into the base, for `SaveChangedFields`): what is left out stays as the target has it.
- **A class default changed later changes what an old save loads as.** A game whose saves must keep the old value raises the version of its state schema and sets it after the load (`Save/CLAUDE.md`, "Version policy").
- **What a full write cannot say, this one cannot either:** a null pointer, and the empty list of a hand-written accessor that writes nothing for it (view variants, named formulas), load as the default where the default is not empty; a pointee is loaded into the default's pointee where there is one, so another derived type there is lost.

## Patches (`ReflectedPatch.h`)

`ReflectedDiff(from, to)` of two objects of one dynamic type gives a `ReflectedPatch`: the type's name and the ops in the order they apply. It has no op exactly when the two are `ReflectedEquals`, except for a field that is never read back (`TextView`), which no patch holds. **It is a public format** (a patch is kept and sent as any reflected object):

- an op is `kind` (`Set`, `Insert`, `Remove`), `path`, `before`, `after`. An `Insert` has no `before`, a `Remove` no `after`;
- a **value text** is the XML of `XmlSerializer`, with no indentation, of a document holding the value under the key `v` (`kPatchValueKey`): `<root v="7"/>`, an object as `<root><v .../></root>`. A pointer is written as a list element is, with its `type`; a null pointer, an empty `Optional` and a list that writes nothing leave no key;
- a **path** is that of `ParsePropertyPath`: serialized field names (a parent's count as own), `[i]` of a sequence, `["key"]` of a map (`[3]` for an integer key of `0` to `kMaxIndex`), `first` / `second` of a pair, `value` of a variant's alternative. A pointer and an engaged `Optional` take no segment: `shape.radius`. A path that **ends** at one means the pointer or the `Optional` itself.

**What the diff names** is the deepest place that differs. A place is `Set` whole when it is a leaf, an `Optional` or a pointer that became empty or engaged, a variant with another index, a pointee of another type, and wherever no deeper path can say it: past `PropertyPathLimits`, a map key a path cannot spell (a control character, too long: the whole map is set), a field a nearer declaration of the same name hides. A **sequence** keeps its equal head and tail, pairs the middle by position, then removes from the highest index down or inserts upwards, so one element removed in the middle is one op; elements are not matched by name or id. A **map** removes, changes, then inserts by key, so a full fixed one has room.

**What is walked** (`ValueAccess.h`, `FieldDesc::access`): reflected objects held by value or through a pointer, sequences, maps, `Optional`, pair, variant, and only where the `Ser::DataAccessor` is the generic one, marked `kWalkable`. Everything else is a **leaf**: scalars, texts, enums, `Value<T>`, opaque types and the values of a hand-written accessor (`Vector<UIVariant>`, `Vector<SceneViewVariant>`). A new accessor takes the mark only if what it writes is what the C++ shape holds, element by element, and (for an object) its load reads into the value as it is; without the mark its value is always set whole.

The diff is an error (`PatchError`) for two types and for what no op can say: a text with a NUL byte (XML cuts it), a value text over `ReaderLimits::kMaxXmlDocumentBytes`, a leaf that cannot be loaded and moved in, a difference outside every field.

## Applying (`ApplyPatch`, `InvertPatch`)

- **In place and atomic.** Each op changes the place its path names and nothing else; after a refused op the ones before it are taken back with the very values they replaced or removed, so pointers and unmarked members come back too. The `before` of an op is not compared with the object: a patch of one object applies to another wherever its paths lead, and then its inverse restores the `before` texts, not what that object held.
- A `Set` or an `Insert` brings a value **read into a default-made one**: inside the named place unmarked members and the identity of pointees start anew. A list that gains or loses an element moves its by-value elements, as any insert does, and a moved `ObjectEvent` member has no listeners.
- **State is written, whatever the editor may do with it:** `readonly`, `hidden` and `range` bind a write by path (`SetProperty`), not a patch.
- **No hooks, no lifecycle** beyond what a load of a value calls (`Initialize`). The caller learns what changed from the op paths. A live scene is edited through `Edit/`, not by this.
- **A value text is read as an XML file is:** leniently (a malformed number is 0, a missing key the default), under the reader limits; what the reader reports refuses the op. A `Value<T>` needs the caller's `ValueLinkScope`.
- **A patch from an untrusted source is not safe as it is:** `PoolString` values and keys are interned, and the pool never frees. Whoever adds such a reader bounds what it interns and gives it a fuzz target (`tests/Fuzz/CLAUDE.md`).
- `InvertPatch` reverses the ops and trades `before` with `after`, `Insert` with `Remove`; it needs the `before` texts true, as `ReflectedDiff` makes them.
