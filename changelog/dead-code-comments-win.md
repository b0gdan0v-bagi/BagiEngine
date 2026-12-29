# Unused reflection names are deprecated, the Mac hardware readers are checked on Apple Silicon

- Version: 1.104.0
- Entry: dead-code-comments-win
- Date: 2026-12-29
- Bump: minor

## Changed
- Deprecated, unused by the engine: `GetClassMeta<T>()`, the concept `ReflectedDerivedFrom` and `DefaultMaker<T>::HasMakeDefault`.
- The editor's internal events `SceneEditedEvent` and `UIRectEditEvent` are removed: nothing sent the first or listened to the second.
- `EditorLayout/Hardware/CLAUDE.md` says what the Mac readers show on Apple Silicon and what is still unchecked (Intel Macs, AMD cards, Linux).

## Migration
- `GetClassMeta<T>()` is `T::GetStaticTypeMeta()`, `ReflectedDerivedFrom` is `std::derived_from`. `HasMakeDefault` has no replacement: `MakeDefault` exists for every type.
