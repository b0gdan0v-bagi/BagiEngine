# Reflection/Diff: comparing reflected objects

## Equality and hash (`ReflectedCompare.h`)

`ReflectedEquals(a, b)` and `ReflectedHash(x)` take any registered `BE_CLASS` / `BE_EVENT` object, by `TypedRef` or by reference (the dynamic type through a base reference), from a `.cpp` that does not include its `.gen.hpp`. `BE_REFLECTED_EQUALITY(Name)` in a class body gives it `operator==`; it is opt-in, because many classes compare their own way or by identity.

**An object is its type's name and what `Serialize` writes.** Equality compares the canonical bytes (`CanonicalSerializer`), never two hashes. So:

- a member with no `BE_REFLECT_FIELD` is invisible; `hidden` and `readonly` fields are state and count;
- `-0.0` equals `+0.0` and NaN equals NaN. A float that a hand-written accessor writes as **text** (`UIEdges`, a UI length) is compared as that text;
- null elements of a factory list are not written, so `[a, null]` equals `[a]`;
- a pointee's type counts where the file names it (`type`); behind a pointer whose accessor writes none, two derived types with the same fields are equal, as a load would make them.

**The hash is a stored value:** equal on every platform, compiler and build. It changes with a type name, a field's name or place in the order, the width of a field, a value, and with the encoding itself; not with offsets, attributes or the compiler. That holds as long as every `Serialize` and accessor writes in an order the values decide: the hash maps save their keys sorted (`PoolString` keys by text), an `eastl::map` saves in its comparator's order (so the comparator compares values, never addresses), and a hand-written `Save` never walks an unordered container.
