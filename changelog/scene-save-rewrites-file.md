# Scene: the editor's Save edits the scene's element of the file in place, and a sprite with a sprite id saves no library fields

- Version: 0.31.18
- Entry: scene-save-rewrites-file
- Date: 2026-11-29
- Bump: patch

## Added
- `PatchSceneElement` (`BECore/Scene/SceneElementPatch.h`): edits a `<scene>` element of a file so that it loads as the current scene, touching only what differs between the two normal forms; attribute order and spelling, explicit defaults and comments of the rest stay. Adapt: nothing.
- `IComponent::IsFieldSaved`: a component can say a reflected field is not written to a file (`SpriteRendererComponent`: `texturePath` and `srcRect` while `spriteId` is set); `AppendNodeElement` takes `keepUnsavedFields` for an element that stands for what was read (a cooked node file). Adapt: nothing; a component whose field is derived from another overrides it.

## Changed
- `SceneConfigWriter` patches an existing `<scene>` element instead of rebuilding it: one field edited gives one changed line. A patched element that does not load back as the live scene is replaced whole by the normal form, with one line in the notes. New elements are still written in the normal form (no defaults, reflection order). The spacing of the whole file stays `XmlDocument::SaveToFile`'s, so a game's `SceneConfig.xml` can still be reformatted on its first save. Adapt: nothing.
- A sprite node with a `spriteId` no longer writes the library's `texturePath` and `srcRect` next to it: a later change of the `TextureLibrary` entry reaches the scene. Adapt: nothing; a hand-written scene that carried them loses them on its next editor Save.
