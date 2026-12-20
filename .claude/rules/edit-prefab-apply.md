---
paths:
  - "src/Modules/BECore/Edit/InstanceOverrides*"
  - "src/Widgets/SceneEditor/PrefabOverridesInspector*"
---

# Apply to prefab and its undo

The detail behind `src/Modules/BECore/Edit/CLAUDE.md`, "What an instance overrides".

- **Apply to prefab** (`ApplyToPrefab`, a `PrefabApplyRequest` of one item, one component or a node and below) writes what the journal says a person edited into the node file of the item's base, the outermost instance, through the open `NodeFileDocument` of `ContentDocuments`: fields by one `SetMany` per node and component, the other kinds by a splice into the form of the file's node (`ChangeForm`, `NodeFileStructure`), one step each, removals first (the last first, so a number among namesakes holds), then the rest in list order; one save per file (unsaved edits of a node file window go with it) and `NodeFileSync::Apply()` at once, so every instance follows and keeps its other overrides. Every scope, a row's too, takes only journaled items; the rest is `skipped` with a reason: a `refusal` (not one a revert only is refused), the file holds it already (a moved thing: apply its removal first), it is below an instance nested in the file (an override of its `<node ref>`), a canvas with a `source`, a value no leaf can say (refuses its component's group), a reference that names nothing inside the file (its target is outside it, or has its id from an override of the instance; anything but a removal that would write one is taken back, a field alone where it can be told). An applied item is none afterwards and its key leaves the journal unless an item left holds it too (a moved component, canvas elements). A failed save takes the steps back out of the document; a Play refuses.
- **Undo of an Apply** (`PrefabApplyResult::undo`, `UndoApplyToPrefab`) is a record, no scene step: the swap drops those, and the document's undo would leave the instance without the override the Apply dropped. It holds per file the history positions and the bytes before (`RestoreFileText`), per instance a snapshot taken before the write, and the forgotten journal keys. Refused, nothing changed, unless every document is where the apply left it, the scene is the same and no Play runs; else the files go back, the sync follows, the instances are made again in place and the keys return.
