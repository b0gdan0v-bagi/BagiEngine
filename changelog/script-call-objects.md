# Scripts: a call carries structs, lists, scene nodes and components

- Version: 1.61.0
- Entry: script-call-objects
- Date: 2026-12-26
- Bump: minor

## Added
- A `BE_FUNCTION` method takes and gives reflected structs, lists, `SceneNode*` and component pointers, from Luau and through `call_method`. Maps, variants and pairs stay C++ only.
- A `void` method whose last parameter is a non-const reference to a list gives that list as its result.
- `self:sceneSystem("<ClassName>")` gives a script a system of its scene that opted in through `SceneSystem::GetScriptObject`.
- `JsonDeserializer::SetNodeResolver` and `JsonStreamSerializer::SetWritesLinks` let a JSON reader and writer carry nodes and components.

## Changed
- A pointer to a class in a `BE_FUNCTION` signature or a `BE_REFLECT_FIELD` needs the whole class; a forward declaration alone no longer compiles. Include the header of the class; the compile error says so.
