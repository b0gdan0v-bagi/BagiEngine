# A serializer has one form of a value, the second is deprecated

- Version: 1.110.0
- Entry: serializer-second-family
- Date: 2026-12-29
- Bump: minor

## Added
- `BinaryFormat::ParseTabledEntry()`: one parser of the entries of a version 2 or 3 stream.

## Changed
- `ISerializer::Write` and `IDeserializer::Read` are deprecated: `WriteAttribute` and `ReadAttribute` are the one form of a value. A serializer or reader of an app no longer has to override the old ones, and files written with them read as before.
- A subclass of `JsonStreamSerializer` that overrides only `Write` is no longer called by the engine.
- Deprecated, used by nothing but their tests: the compile-time helpers `HasField`, `GetFieldInfo`, `ForEachField`, `ForEachFieldStatic`, `HasMethod`, `GetMethodInfo`, `ForEachMethod`, `InvokeMethod`; also `ParseEntryV2` and `ParseEntryV3`.
- The reflection generator loses its unused template, methods and the ignored option `--settings`.

## Migration
- `Write(name, value)` is `WriteAttribute(name, value)`, `Read(name, value)` is `ReadAttribute(name, value)`. In an XML file the first form is a child element with text, the second an attribute, so a hand-written pair changes both sides at once.
- A subclass of `JsonStreamSerializer` overrides `WriteAttribute`.
- `ParseEntryV2` and `ParseEntryV3` are `ParseTabledEntry`.
