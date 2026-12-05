# Reflection/Diff: comparing reflected objects

## Equality and hash (`ReflectedCompare.h`)

`ReflectedEquals(a, b)` and `ReflectedHash(x)` take any registered `BE_CLASS` / `BE_EVENT` object, by `TypedRef` or by reference (the dynamic type through a base reference), from a `.cpp` that does not include its `.gen.hpp`. `BE_REFLECTED_EQUALITY(Name)` in a class body gives it `operator==`; it is opt-in, because many classes compare their own way or by identity.

**An object is its type's name and what `Serialize` writes.** Equality compares the canonical bytes (`CanonicalSerializer`), never two hashes. So:

- a member with no `BE_REFLECT_FIELD` is invisible; `hidden` and `readonly` fields are state and count;
- `-0.0` equals `+0.0` and NaN equals NaN. A float that a hand-written accessor writes as **text** (`UIEdges`, a UI length) is compared as that text;
- null elements of a factory list are not written, so `[a, null]` equals `[a]`;
- a pointee's type counts where the file names it (`type`); behind a pointer whose accessor writes none, two derived types with the same fields are equal, as a load would make them.

**The hash is a stored value:** equal on every platform, compiler and build. It changes with a type name, a field's name or place in the order, the width of a field, a value, and with the encoding itself; not with offsets, attributes or the compiler. That holds as long as every `Serialize` and accessor writes in an order the values decide: the hash maps save their keys sorted (`PoolString` keys by text), an `eastl::map` saves in its comparator's order (so the comparator compares values, never addresses), and a hand-written `Save` never walks an unordered container.

## Leaving default fields out (`ChangedFields.h`)

`SaveNonDefaultFields(serializer, x)` writes what `Serialize` writes minus the fields that save as those of a default-made object of the dynamic type; any serializer. `SaveChangedFields` takes the base from the caller and refuses another dynamic type. A struct held by value (`FieldDesc::loadsInPlace`, `TypeKind::Object`) that differs is pruned member by member against what the **owner's** default holds there; everything else (containers, pointees, pairs, variants, `Value<T>`) is written whole. Always written: a `required` field, an `Optional` (a load that finds no key empties it) and a field of an opaque type (`UIColor`, the flat styles: such an accessor may change the target without its key).

- **The load goes into a default-made object** (into the base, for `SaveChangedFields`): what is left out stays as the target has it.
- **A class default changed later changes what an old save loads as.** A game whose saves must keep the old value raises the version of its state schema and sets it after the load (`Save/CLAUDE.md`, "Version policy").
- **What a full write cannot say, this one cannot either:** a null pointer, and the empty list of a hand-written accessor that writes nothing for it (view variants, named formulas), load as the default where the default is not empty; a pointee is loaded into the default's pointee where there is one, so another derived type there is lost.
