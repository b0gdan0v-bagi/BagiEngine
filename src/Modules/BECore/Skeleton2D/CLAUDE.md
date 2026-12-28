# Skeleton2D

The engine's own 2D skeletal animation: reflected data, a validator for untrusted files, a pure runtime (no scene, renderer, GPU or clock; one thread) and its drawing. The scene component is "The component". Tests are `tests/BECore/Skeleton*Test.cpp`; `tests/BECore/SkeletonTest/SkeletonTestData.h` builds their shared skeleton.

## Conventions

- **Names** carry the prefix `Skeleton` (`Slot`, `Bone` and `Skin` are nested names elsewhere); the structs of the data live together in `SkeletonData.h`. `BE_CLASS` gives a struct a vptr, so none is an aggregate: default-construct and assign the fields.
- **Space and units:** the engine's 2D scene (`Math/CLAUDE.md`, "3D conventions"): +Y down, a positive angle turns +X toward +Y (clockwise on screen). Data angles are degrees, the maths inside is radians; a world transform is an `Affine2D`.
- **Untrusted input:** a skeleton file is content from anywhere; a bad one is a refusal with a short sentence, never an assert (`Model/CLAUDE.md`, "Untrusted bytes"); the fuzz target `Skeleton` (`tests/Fuzz/CLAUDE.md`) holds the reader and the runtime to it.
- **No allocation in a steady frame:** the runtime objects size their arrays at construction.
- No code here is taken from a third-party skeleton runtime; the transform rules are pinned by hand-computed numbers.

## The format (`SkeletonData`)

The field names are the format (no underscore, so they are the attributes and elements of the file): importers write them. A file is `<root><skeleton name="..."><bones><item .../></bones>...</skeleton></root>`; every field is optional, the defaults are the setup values of an upright bone.

- **Bones** are one array, a parent before its children (`parent` -1 is a root); the setup pose is the bone's own fields. **Slots** are the draw order, first is behind. **Attachments** are regions or meshes; `sprite` names a `TextureLibrary` entry, so the data holds no path (see "Drawing"). **Skins:** skin 0 is the default; the others hold entries for some slots only and win over it for those.
- **Clips hold offsets from the setup pose:** rotate, translate and shear ADD to the setup value, scale MULTIPLIES it, so a bone with no timeline stays at rest and an importer copies values without a rebase.
- **Keys:** one key has one `curve` for all its values; the bezier controls belong to the segment that STARTS at the key, normalised to it (x over time, y over value).
- **`SkeletonLimits`** bound what a file may hold: the validator refuses over them, so they also bound what a loader allocates.
- The `Find*` lookups by name are linear, for tools and set-up code; frame code keeps indices.

## The validator (`ValidateSkeleton`)

The first fault comes back as one short sentence with its place. **A skeleton that passes is whole**: every later function indexes without a check, so a fault is never "fixed" or skipped, and nothing else in this folder validates.

- **Limits come first**, before any loop over the contents. Keys are limited over the whole file, the events of a clip apart from them, since the animator reserves a pass of them per track.
- **What "whole" means:** a default skin exists; names are not empty, within the limit and unique per kind (the attachments of one slot in one skin included; event names may repeat); a bone's parent comes before it; every index is in range; every enum is one of its names (a binary file can hold any number); every float is finite; an attachment fits its kind; the weights of a vertex add up to 1; key times rise strictly inside the clip's duration; a draw order key is empty (the setup order) or a permutation of the slots. Only a Bezier key has its time controls held to 0..1 (so the curve is a function of time).
- **Not required:** events in time order, a setup attachment that exists in a skin (a name that is nowhere draws nothing), a weight between 0 and 1. **Not guaranteed:** a finite result (a scale of 1e30 on a deep chain overflows; the limits are about size).

## The pose (`SkeletonPose`)

The world maps are in the skeleton's own space: a root's parent is the identity, and the owner's placement (the scene node) is put in front by the caller and never stored. Whoever writes the local values calls `ComputeWorld()` after.

- **The local map** of a bone is written from its axes, not through `Affine2D::Compose` (its shear is one x offset): x axis `(cos(r + shearX), sin(r + shearX)) * scaleX`, y axis `(-sin(r + shearY), cos(r + shearY)) * scaleY`, origin `(x, y)`. So `shearX` and `shearY` each turn their own axis, and a rotation of 90 takes +X to +Y (down).
- **World map** = the parent's map applied to the local one. `inherit` only changes which part of the parent's map reaches the child's **axes**; the child's **place** always goes through the parent's whole map. `Normal`: all of it. `OnlyTranslation`: none. `NoRotation`: the parent's map turned back by the heading of its x axis, so its scale and shear stay; the child's world rotation is its own exactly when the parent's scale is uniform (an uneven scale keeps acting along the parent's own axes). `NoScale`: each parent axis cut to unit length, so its rotation and the angle between its axes stay.
- A parent axis of zero length has no heading to remove or length to cut: for `NoRotation` and `NoScale` the child gets its local axes (no NaN). `Normal` stays the plain product, so a flattened parent flattens the child.

## Attachments and sampling

`SkeletonSkinning.h`, `SkeletonCurve.h` and `SkeletonSampler.h` state their contracts at the declarations. What they leave out:

- `ResolveAttachment` scans a skin linearly, so a caller drawing many skeletons resolves when the skins or attachment names change, not every frame.
- A weighted vertex is computed in the map of each influence's own bone, never the slot bone's, so there is no bind matrix to keep.
- Rotation between two keys is linear in degrees with no wrap: the author writes the turn they mean.

## Playing (`SkeletonAnimator.h`)

The twin of `ModelAnimator` (`Model/CLAUDE.md`, "Playing"): the same rules unless stated here. The time and fade rules of both are `Clips/ClipTrack.h`.

- **Tracks** are put over the setup pose in order. A track covers what is below only where its clip has a timeline, by its weight and inside its mask; the rest shows through and goes on moving. Track 0 is the base and takes no mask. A mask (the bones named and everything below them) is baked at `SetTrackMask`.
- **Cross-fade:** `Play` or `Stop` with a `fade` mixes what the track showed into what comes, linearly in time, the outgoing clip playing on; to or from no clip it fades against what is below, by the shares. An interrupted fade starts from the track as it was, kept still, so nothing jumps. `Play` of the clip the track plays (unless `restart`) and `Stop` of a track that fades out leave the fade running, so code may call them every frame.
- **`IsMoving()`** says whether another `Advance()` can change what `Evaluate()` gives: a track of a weight above 0 has a clip that still runs, or a fade. An event of a clip is not a change of the pose.
- **Time:** a looping clip wraps, a one-shot holds its end and is `IsFinished`. A speed below 0 or not finite is 0; a step not above 0 or not finite does nothing; a clip of no duration shows its pose at 0.
- **Events** (`Advance` returns the ones passed, valid until the next call): after the old time up to and including the new one, the start too in the first step of a play; across a wrap the tail then the head, so an event at the clip's end comes at the end of the loop and one at 0 at the wrap; a step as long as the clip passes each event once. Only a track's current clip reports, never one that fades out, was stopped or sits on a track of weight 0. `SetTime` is a seek and reports nothing. A clip of no duration reports its events at 0 once.

## Loading (`SkeletonLoader.h`)

`.skeleton.xml` and `.skeleton.bin` are read through `OpenDeserializer` (the plain binary of an asset, not the content `.bin` of the cook). A value the deserializer could not read refuses the file like a validator fault: the default it would leave is a wrong skeleton, not a missing one. A `Loaded` resource is whole.

## Drawing (`SkeletonSprites.h`, `SkeletonBatch.h`)

- **The sprite set** is one per `SkeletonData`, shared by every instance: the data holds no path, so pictures are found at `Bind`, never per frame.
- **Sprite indices are stable** over a rebind, but a sprite that did not resolve may resolve after one: a caller that kept `kNoSprite` asks again when `GetBindCount()` moved. Such a sprite is one warning per bind and draws nothing.
- **The batch builder** knows no node: `Build(pose, placement)` gives scene units for `DrawGeometry`; view, clip and opacity are the renderer's. A slot with nothing to show is skipped and breaks no run.
- **Runs:** one per stretch of one texture and blend. **Indices count from the run's first vertex**, which is what `DrawGeometry` takes. A mirrored placement keeps the index lists: the renderers cull no faces.
- `Draw` is one `DrawGeometry` per run, so with batching on, skeletons that share a texture and blend are one batch.
- **A non-finite result is skipped whole** (a hostile scale or placement): no NaN reaches a GPU.
- `Build` never allocates: the buffers are sized to the worst case of the data (every skin, summed).

## The component (`Scene/Components/SkeletonComponent.h`)

- **One sprite set per resource and scene**, in `SkeletonSpriteSystem` (a `SceneSystem`): the textures are GPU objects that go on `ApplicationCleanUpEvent` (after `WaitIdle()`), before the components die, so no component owns them; nothing is bound again after it. A set keeps its address while acquired. `Refresh()` rebinds every set once when `TextureLibrary::GetRevision()` moved.
- **Made at the first update**, not at attach: the node's transform and rect may attach later, and a missing file must not fail it. A file that fails to load is not tried again before a write of `skeleton`. A scene never updated (the editor's Edit state) draws nothing until a write of `skeleton` binds it (setup pose).
- **Origin and placement:** the origin is the bottom centre of the node's unturned box, because figures stand on their feet; the box map is the whole transform, so a turned, scaled or mirrored node carries the skeleton. A node with no rect has its position as the origin. No transform draws nothing (one warning); a flat box too.
- **Built and drawn together** in `OnDraw()`, which draws every time and builds only when the pose was evaluated, or the placement, the skins or the set's `GetBindCount()` moved, or the builder is new: the textures of the runs are valid only until the set is bound again, which an update or a write of `skeleton` does.
- **Layers and calls:** the base clip is track 0 and `_layers[i]` is track i + 1; `Play` / `Stop` / `SetLayerWeight` write the fields, so a reloaded skeleton goes on with them, and refuse an unknown layer or clip with nothing changed (one error per name until the skeleton changes; a clip is unknown only to a loaded skeleton). A list of layers that code made longer or shorter makes the player again. `state` is readonly and never saved.
- **Events:** every event `Advance` passes is sent as `SkeletonEvents::SkeletonClipEventFired`, by name too, so `<binding on="SkeletonClipEventFired">` reacts. All are built before the first is sent (a handler may edit what the names come from) and the rest of the step is dropped when a handler took the component out of the scene. Never made by name.
- **Content:** a new component, so no migration step and no `kContentVersion` bump. `ReportProblems` (`content_validate`) loads no file; an unconfigured component (no `skeleton`) is no problem. Names that need the file (clip, bone, skin) are the runtime's one error each.
- Not covered: culling (an `OnDraw()` is never culled), a skeleton file that changes on disk.

```xml
<component type="SkeletonComponent" skeleton="heroes/knight.skeleton.xml" clip="idle">
  <layers><item name="upper" clip="wave" weight="0.8"><bones><item value="arm"/></bones></item></layers>
</component>
```
