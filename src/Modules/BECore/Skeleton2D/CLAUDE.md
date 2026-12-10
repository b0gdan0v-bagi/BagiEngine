# Skeleton2D

The engine's own 2D skeletal animation: reflected data, a validator for untrusted files and a pure runtime (no scene, renderer, GPU or clock; one thread) and its drawing; the scene component is "The component".

| File | Does |
|------|------|
| `SkeletonData.h/.cpp` | the format (reflected plain structs, `SkeletonLimits`) and the lookups by name |
| `SkeletonValidate.h/.cpp` | `ValidateSkeleton`: the gate every file passes |
| `SkeletonPose.h/.cpp` | `SkeletonPose`: local values, world maps, slot colours and attachments, draw order |
| `SkeletonSkinning.h/.cpp` | `ResolveAttachment`, `GetAttachmentVertexCount`, `ComputeAttachmentVertices`: an attachment to world vertices |
| `SkeletonCurve.h/.cpp` | `EvaluateCurve`, `SampleKeys`: the curve of a segment and the values of a channel at a time |
| `SkeletonSampler.h/.cpp` | `SampleClip`, `BlendPoseInto`, `CollectClipEvents`: a clip at a time into a pose, and the events of a time interval |
| `SkeletonAnimator.h/.cpp` | `SkeletonAnimator`: tracks, cross-fades, masks and passed events over a pose |
| `SkeletonSprites.h/.cpp` | `SkeletonSpriteSet`: the sprites the attachments name, resolved once at bind; `ResolveLibrarySprite` |
| `SkeletonBatch.h/.cpp` | `SkeletonBatchBuilder`: a pose into vertices, indices and runs of one texture and blend |
| `SkeletonResource.h/.cpp`, `SkeletonLoader.h/.cpp` | the validated data as an `IResource`, its loader and `ReadSkeletonData` |

## Conventions

- **Names** carry the prefix `Skeleton` (`Slot`, `Bone` and `Skin` are nested names elsewhere); the structs of the data live together in `SkeletonData.h`, as `Particles/ParticleEffect.h` does. `BE_CLASS` gives a struct a vptr, so none is an aggregate: make one by default construction and assign the fields.
- **Space and units:** the engine's 2D scene (`Math/CLAUDE.md`, "3D conventions"): +Y down, a positive angle turns +X toward +Y (clockwise on screen). Data angles are degrees, the maths inside is radians; a world transform is an `Affine2D`.
- **Untrusted input:** a skeleton file is content from anywhere; a bad one is a refusal with a short sentence, never an assert (`Model/CLAUDE.md`, "Untrusted bytes"); the fuzz target `Skeleton` (`tests/Fuzz/CLAUDE.md`) holds the reader and the runtime to it.
- **Zero allocations in a steady frame:** the runtime objects size their arrays at construction.
- No code here is taken from, or checked against, a third-party skeleton runtime; every transform rule is pinned by numbers computed by hand.

## The format (`SkeletonData`)

`name`, `bones`, `slots`, `skins`, `clips`. The field names are the format (no underscore, so they are the attributes and elements of the file): importers write them. A file is `<root><skeleton name="..."><bones><item .../></bones>...</skeleton></root>`; every field is optional, the defaults are the setup values of an upright bone.

- **Bones** are in one array, a parent before its children (`parent` -1 is a root). The setup pose is the bone's own fields (`x`, `y`, `rotation`, `scaleX`, `scaleY`, `shearX`, `shearY`, `inherit`).
- **Slots** are the draw order, first is behind; a slot sits on a bone, has a colour (straight alpha), a blend mode and the name of its setup attachment.
- **Attachments** are `Region` (a box in the slot bone's space) or `Mesh` (`uvs`, `triangles`, and `positions` or weighted `influences`). `sprite` names a `TextureLibrary` entry, so the data holds no path and the picture is resolved once when the skeleton is bound for drawing (see "Drawing"). A mesh's `uvs` are 0..1 over the sprite's own rect.
- **Skins:** skin 0 is the default skin; the others hold entries for some slots only and win over it for those.
- **Clips hold offsets from the setup pose:** rotate, translate and shear ADD to the setup value, scale MULTIPLIES it, so a bone with no timeline stays at rest and an importer copies values without a rebase.
- **Keys:** a `SkeletonKey` holds up to four values (`v0` to `v3`: a rotation uses one, a translate, scale or shear two, a colour four as 0..255 floats), and ONE `curve` for all of them. The bezier controls belong to the segment that STARTS at the key, normalised to it (x over time, y over value). The values are not named `a` to `d` because the generated `Deserialize` has a parameter `d`, which a field of that name would hide.
- **`SkeletonLimits`** are named constants that bound the counts of bones, slots, skins and clips, the keys of a file, the events of a clip, the vertices of a mesh, the influences of a vertex, the length of a name and the duration of a clip. The validator refuses over them, so they bound what a loader allocates.
- `FindBone`, `FindSlot`, `FindSkin` and `FindClip` are linear lookups for tools and set-up code; frame code keeps indices.

## The validator (`ValidateSkeleton`)

Returns `std::expected<void, String>`: the first fault as one short sentence with its place (`clip 0 'wave': bone timeline 1: rotate: key 2: ...`), text of the file cut by `UIText::Excerpt`. **A skeleton that passes is whole**: every later function indexes without a check, so a fault is never "fixed" or skipped, and nothing else in this folder validates.

- **Limits come first**, before any loop over the contents: the counts of bones, slots, skins and clips, the keys over the whole file (rotate, translate, scale, shear, colour, attachment and draw order keys) and the events of one clip (apart from the keys, since the animator reserves a pass of them per track).
- **What "whole" means:** a default skin exists; names are not empty, within the name limit, and unique per kind (bones, slots, skins, clips, and the attachments of one slot in one skin; event names may repeat); a bone's parent comes before it; every bone, slot and skin-entry index is in range; every enum is one of its names (a binary file can hold any number); every float is finite; an attachment fits its kind (a region has no mesh data; a weighted mesh has no `positions`; `uvs` give the vertex count; the weights of a vertex add up to 1 within `kWeightSumTolerance`); a clip's duration is 0 to the duration limit, key times rise strictly and stay inside it, colour keys are 0..255, the bezier time controls of a Bezier key are 0..1 (so the curve is a function of time; the controls of other keys only have to be finite), a draw order key is empty (the setup order) or a permutation of the slots.
- **Not required:** events in time order, a setup attachment that exists in a skin (a name that is nowhere draws nothing), a weight between 0 and 1. **Not guaranteed:** a finite result (a scale of 1e30 on a deep chain overflows; the limits are about size).

## The pose (`SkeletonPose`)

Made over a validated `SkeletonData` (it keeps a pointer: the data outlives it) with every array sized once, so `ResetToSetup()` and `ComputeWorld()` allocate nothing. Whoever writes the local values calls `ComputeWorld()` after. The world maps are in the skeleton's own space: a root's parent is the identity, and the placement of the owner (the scene node) is put in front by the caller and never stored.

- **The local map** of a bone is written from its axes, not through `Affine2D::Compose` (its shear is one x offset): x axis `(cos(r + shearX), sin(r + shearX)) * scaleX`, y axis `(-sin(r + shearY), cos(r + shearY)) * scaleY`, origin `(x, y)`. So `shearX` and `shearY` each turn their own axis, and a rotation of 90 takes +X to +Y (down).
- **World map** = the parent's map applied to the local one, in one pass, parents first. `inherit` only changes which part of the parent's map reaches the child's **axes**; the child's **place** always goes through the parent's whole map. `Normal`: all of it. `OnlyTranslation`: none (the child's axes are its own). `NoRotation`: the parent's map turned back by the heading of its x axis, so its scale and shear stay and the child's world rotation is its own (exactly when the parent's scale is uniform; an uneven scale keeps acting along the parent's own axes). `NoScale`: each parent axis cut to unit length, so its rotation and the angle between its axes stay.
- A parent axis of zero length has no heading to remove or length to cut: for `NoRotation` and `NoScale` the child gets its local axes (no NaN). `Normal` stays the plain product, so a flattened parent flattens the child.

## Attachments to vertices (`SkeletonSkinning.h`)

- **`ResolveAttachment`** finds the attachment of a slot by name in the active skins (indices, in the order they were put on): the last one with the entry wins, then the default skin 0, which is always the fallback, so equipment is one skin per item over the default. It scans the entries of a skin linearly and allocates nothing; a caller that draws many skeletons resolves when the skins or the attachment names change, not every frame.
- **Region corners** come top-left, top-right, bottom-right, bottom-left of the box (`kRegionUvs` is the unit square in the same order); the box is scaled, then turned by `rotation`, both about its centre `(x, y)` in the slot bone's space, then goes through the slot bone's world map. A mesh's uvs come from the data.
- **Mesh vertices:** unweighted, `positions` through the slot bone's world map; weighted, the sum over a vertex's influences of `weight` times the point `(x, y)` in the world map of the influence's own bone (the slot bone is not used, so the vertices are in skeleton space with no bind matrix to keep). A vertex's influences are the next `influenceCounts[v]` entries of `influences`.
- `ComputeAttachmentVertices` returns false and writes nothing when `out` is smaller than the vertex count; the pose must have had `ComputeWorld()`.

## Sampling (`SkeletonCurve.h`, `SkeletonSampler.h`)

- **A segment** goes from key `i` to key `i + 1` by the curve of key `i`: `Linear`, `Stepped` (key `i`'s value until the next key) or `Bezier` (the time progress goes through x(s) of the cubic by `kBezierSteps` bisections, the eased progress is y(s); x is monotone because the validator keeps the controls' x in 0..1). Before the first key the first key's values hold, after the last the last's, and the end points are exact. The key search is binary and keeps no cache, so a seek backward gives what playing to there gives.
- **Offsets:** the target of a channel is the setup value plus the clip's offset (times it, for a scale), so a clip with no timeline for a bone leaves it where the pose had it. Rotation between two keys is linear in degrees with no wrap: the author writes the turn they mean.
- **`alpha`** of `SampleClip` is how far from what the pose holds to the clip's value: 1 replaces, below it translate, scale, shear and colour mix linearly and rotation by the shorter turn (`BlendDegrees`); the attachment and the draw order cannot mix and switch from 0.5. Before the first key of an attachment or draw-order timeline the pose is left alone, which after `ResetToSetup()` is the setup. A bone mask also keeps out the slots on the masked-out bones and the draw order (it is no bone's).
- **Shares** (`SkeletonChannelShares`): per channel 0 (what is below shows) or 1 (the clip's value), which `SampleClip` reports. The animator mixes them in a fade; `BlendPoseInto` applies a content over a pose by them.
- **Events** are `CollectClipEvents`: `(from, to]`, or `[from, to]` for the first step of a play; time order, a tie in the order of the file, and the file need not be sorted. A looping clip that wrapped asks for the two parts of its step.

## Playing (`SkeletonAnimator.h`)

The twin of `ModelAnimator` (`Model/CLAUDE.md`, "Playing"): the same rules unless stated here. It needs a `SkeletonPose` and no scene or clock; the caller gives `dt`. A steady `Advance` and `Evaluate` allocate nothing: `AddTrack` sizes the scratch contents and reserves the passed-event buffer.

- **Tracks** are put over the setup pose in order. A track covers what is below only where its clip has a timeline, by its weight and inside its mask; the rest shows through and goes on moving. Track 0 is the base and takes no mask. A mask is baked per bone at `SetTrackMask` (the bones named and everything below them).
- **Cross-fade:** `Play` or `Stop` with a `fade` mixes what the track showed into what comes, linearly in time, the outgoing clip playing on; to or from no clip it is a fade against what is below, by the shares. An interrupted fade starts from the track as it was, kept still (a content with its shares), so nothing jumps. `Play` of the clip the track plays (loop and speed only, unless `restart`) and `Stop` of a track that fades out leave the fade running, so code may call them every frame.
- **`IsMoving()`** says whether another `Advance()` can change what `Evaluate()` gives: a track of a weight above 0 plays a clip of a duration and a speed above 0 that loops or has not reached its end, or a fade runs on it. An event of a clip is not a change of the pose.
- **Time:** a looping clip wraps, a one-shot holds its end and is `IsFinished`. A speed below 0 or not finite is 0; a step that is not above 0 or not finite does nothing; a clip of no duration shows its pose at 0.
- **Events** (`Advance` returns the ones passed, valid until the next call): after the old time up to and including the new one; the start too in the first step of a play; across a wrap `(old, duration]` then `[0, new]`, so an event at the end of the clip comes at the end of the loop and one at 0 at the wrap; a step as long as the clip passes each event once. Only a track's current clip reports, never one that fades out, was stopped or sits on a track of weight 0. `SetTime` is a seek and reports nothing. A clip of no duration reports its events at 0 once.

## Loading (`SkeletonLoader.h`)

`.skeleton.xml` and `.skeleton.bin` are read through `OpenDeserializer` (the plain binary of an asset, not the content `.bin` of the cook), the root object is named `skeleton` (`kSkeletonRootName`). `ReadSkeletonData` reads it and runs `ValidateSkeleton`; a value the deserializer could not read is a refusal as well (the default it would leave is a wrong skeleton, not a missing one). A refused file is a `Failed` `SkeletonResource` with no data and one log line, so a resource that is `Loaded` is whole. The loader is CPU only and may run on a pool thread.

## Drawing (`SkeletonSprites.h`, `SkeletonBatch.h`)

- **The sprite set** is one per `SkeletonData`, shared by every instance of the skeleton: the data holds no path, so the pictures are found at `Bind` (the default resolver is `ResolveLibrarySprite`, the two calls of `SpriteRendererComponent::ReloadTexture`), never per frame. It holds the textures and the uv rectangle of each sprite over the whole texture.
- **Indices are stable:** a sprite's index is its first occurrence in the data and never changes over a rebind, so code that keeps indices stays right after the `TextureLibrary` changed. `FindSprite` answers `kNoSprite` for a sprite that did not resolve, so what was kept as "missing" is stale after a rebind: `GetBindCount()` says when to ask again.
- **`Release()`** lets go of the textures and keeps the indices (`GetResolved()` is 0, `GetBindCount()` moves, so a builder draws nothing); it is for the clean-up of the renderer and says nothing.
- **A sprite that does not resolve** (unknown name, no texture, a texture without size) is one `LOG_WARNING` per bind, never per frame; the attachments that name it draw nothing.
- **The batch builder** (`SkeletonBatch.h`) turns a pose into `Vertices()`, `Indices()` and `Runs()`. It knows no node: `Build(pose, placement)` takes an `Affine2D` from skeleton space to scene space (+Y down on both, so nothing is flipped). Positions are scene units for `DrawGeometry`; the view, clip and opacity are the renderer's.
- **Order and skips:** slots go in the pose's draw order, first is behind. A slot with no attachment, a name no active skin has, or a sprite that did not resolve is skipped and does not break a run, so a hidden slot between two runs of one texture and blend leaves them one.
- **Runs:** a new run starts when the texture or the slot's blend differs from the open one. **Indices count from the run's first vertex**, which is what `DrawGeometry` takes (the span passed starts there). A mirrored placement keeps the index lists: the renderers cull no faces.
- **`Draw(IRenderer&)`** is one `DrawGeometry` per run, each under a `ScopedBlendMode` of its run (the renderer's mode is the same after), so a skeleton of one texture and blend is one call and, with batching on, the skeletons that share them are one batch of the renderer.
- **Colour** is straight alpha: slot colour times attachment colour per channel, rounded; nothing else touches it. Uvs map the attachment's 0..1 into the sprite's rectangle.
- **A non-finite result is skipped whole:** the data is validated finite, the result of a hostile scale or placement is not (see "The validator"), and no NaN reaches a GPU. Nothing of that attachment is written.
- **Memory:** the buffers and the scratch are sized at construction to the worst case of the data (every skin, summed), so `Build` never grows them. The attachment and sprite of a slot are looked up again only when its attachment name, the skins or the set's `GetBindCount()` changed. `SetSkins` copies into storage sized to the skin count (a longer list is cut).

## The component (`Scene/Components/SkeletonComponent.h`)

- **One sprite set per resource and scene**, in `SkeletonSpriteSystem` (a `SceneSystem`): the textures are GPU objects that go on `ApplicationCleanUpEvent` (after `WaitIdle()`, as `SceneSpatialSystem` does), before the components die, so no component owns them. `Acquire` / `Release` count the components; a set keeps its address while acquired. `Refresh()` rebinds every set once when `TextureLibrary::GetRevision()` moved (an integer compare per update); after the clean-up nothing is bound again. A texture the `ResourceManager` evicts is not noticed: the set holds its handle.
- **Made at the first update**, not at attach: the node's transform and rect may attach later, and a missing file must not fail the attach. A file that fails to load is not tried again before a write of `skeleton`; the loader already said why. `OnDetached` gives back the builder, the player, then the set. A scene that is never updated (the editor's Edit state) draws nothing.
- **Origin and placement:** the origin is the bottom centre of the node's unturned box (`FindNodeBox`), because figures stand on their feet; the box map is the whole transform, so a turned, scaled or mirrored node carries the skeleton. A node with no rect has a box of no size: the origin is its position. No transform draws nothing (one warning); a flat box too.
- **Built and drawn together** in `OnDraw()`: the textures of the runs are valid until the set is bound again, which only an update does. Names (`clip`, `skins`) are resolved to indices when bound or written, never per frame.
- **Layers and calls:** the base clip is track 0 and `_layers[i]` is track i + 1 (a bone mask, a weight); `Play` / `Stop` / `SetLayerWeight` write the fields, so a reloaded skeleton goes on with them, and refuse with nothing changed an unknown layer or clip (one error per name until the skeleton changes). A longer or shorter list written by code makes the player again. `state` (readonly, never saved) is one `SkeletonTrackState` per track.
- **Events:** every event `Advance` passes is sent as `SkeletonEvents::SkeletonClipEventFired` (the file's three values, the clip, the layer's name, the node), by name too, so `<binding on="SkeletonClipEventFired">` reacts. All are built before the first is sent (a handler may edit what the names come from) and the rest of the step is dropped when a handler took the component out of the scene. Never made by name.
- Not covered: culling (an `OnDraw()` is never culled), a skeleton file that changes on disk.

Tests: `tests/BECore/Skeleton*Test.cpp`; `tests/BECore/SkeletonTest/SkeletonTestData.h` builds the skeleton every test uses.
