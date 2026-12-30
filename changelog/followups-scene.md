# An undone prefab apply gives back what it took, a drag gives way to other writers, and content over the size limit is refused before it is written

- Version: 1.118.0
- Entry: followups-scene
- Date: 2026-12-30
- Bump: minor

## Added
- `SceneEvents::SceneComponentRemovingEvent`: sent before the edit history takes a component off a node, so a drag of it ends first.
- `IDeserializer::SetRefusesNul()`: a reader that refuses a text with a NUL byte. The control methods that put components and document values use it.
- `XmlDocument::CanonicalSize()` and `NodeSnapshot::WithChanges()`.
- A list of `NodeId` is saved and loaded as a reflected field.

## Changed
- The undo of an apply to a prefab gives every other instance back what the apply took from it and keeps what was done to it since.
- A drag in the Viewport no longer writes back the parts it did not change: what an agent or another panel wrote into them during the drag stays.
- A scene, a config, a node file or a document that would be over the size a content file may have is refused at the save, and the file stays as it was. Before, it was written and the next load refused it.
- The overrides of an instance are not told against a prefab that a nesting or size limit cut, so a revert cannot remove what stands below the cut.
- A component or child node that two writers added to a file in the same form is written once.
- `null` for an optional parameter of a control method counts as left out in the methods of scenes, documents, events, audio, jobs, render quality and script state.
- A refused edit of a reference names the nested node file the reference is written in, not the outermost one.
- A migration refuses a backup or output folder that is a `config` folder or in one, also in a run that writes no source.
- The content cook and its check say why a source file was refused instead of "does not parse".
- A scattered model whose level 0 is wholly skinned is drawn from its first rigid level at every near distance.
- A disabled streamed world lets go of the assets of the pieces it removes.
- A change made outside the undo history while no scene is bound marks every loaded scene as unsaved.
