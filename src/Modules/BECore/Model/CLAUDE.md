# Model: 3D models from `.glb`

An animated 3D model, read from binary glTF 2.0: its data on the CPU and its form on the GPU ("On the GPU"). The reader is the engine's own, over `JsonTape`: no vendored library, the engine's types, no exceptions. The conventions of glTF (right-handed, Y up, counter-clockwise front faces) are the engine's (`Math/CLAUDE.md`), so nothing is converted.

An app loads one as a `ModelResource` through `ResourceManager` (`ModelLoader`, any `.glb` path, also `LoadAsync`); `ImportGlb()` is the same without files and services. A file that does not load is a `Failed` resource with no content and one log line that says why.

## Reload of a changed file (`ModelHotReload.h`)

In the editor a `.glb` of `assets/` that the watcher reports, or one handed to `Reload()`, is imported again and replaces the cached model; `ModelReloadedEvent` then tells whoever holds the old one to load the path again. It is a **new resource, never a change of the old one**: render data, shape caches and animators are keyed on its address and borrow its data. Only a file that imports replaces anything, so one half written or refused leaves the last model (a removed file too), and a model that had failed is taken in once its file is fixed. No field of a scene is written, so there is nothing to undo or save.

## The engine's verdict on a file (`ModelCheckCommand.h`)

`<exe> --check-model=<file>` is a mode of every app executable for tools that have no editor: it is `ImportGlb()` itself, so what it passes the app loads. It prints one JSON line (`CheckModelFile()` says what is in it) and exits before any window, GPU, content or control server. The check over bytes is `InspectModel()` (`ImportGlb()` + `CountModel()` + `CountModelLevels()` to a `ModelReport`; `vertices` and `triangles` count every mesh, lower levels too, so the full model alone is `levels[0]`): `CheckModelFile()` and the asset import of `Widgets/AssetBrowser` both call it, so a file one passes the other passes. ctest `<Name>ModelCheck` of a desktop app executable asks it about every `.glb` of the content roots (`CI/scripts/check_models.py`). Exit 0: read; 1: refused; 2: no verdict (the flag is wrong or the file cannot be read; stderr says why, stdout is empty). Desktop only.

`<exe> --make-model-lods=<in.glb> --model-lods-out=<out.glb>` (`ModelLodCommand.h`: the other flags) is the same kind of mode over `MakeModelLods()`, for art generation: one JSON line, exit codes as the check's. The output may be the input, is replaced atomically and is not touched on a refusal.

## Untrusted bytes

A model or layout file is content from anywhere: a bad one is a refusal with a sentence that says why, never an assert. Every length, offset and index is checked against the bytes before it is used, and nothing is allocated from a count before that. The sentence is one short line, so text of the file in it is cut (`UIText::Excerpt`). Fuzzed by `Glb` and `GltfLayout` (`tests/Fuzz/CLAUDE.md`).

| File | Does |
|------|------|
| `GltfImport.h` | `ImportGlb()`: the whole file into `ModelData`; the materials and images in its `.cpp`, the meshes in `GltfMeshes.cpp`, nodes and skins in `GltfSkeleton.cpp`, levels of detail in `GltfLods.cpp`, clips in `GltfAnimations.cpp`, collision parts in `GltfCollision.cpp` |
| `ModelSimplify.h` | Fewer triangles over a subset of a mesh's vertices |
| `ModelCardThin.h` | The level of cut-out cards: whole cards dropped, the rest grown so the crown keeps its area |
| `GltfLodWriter.h` | `MakeModelLods()` ("Making levels"), with `GltfLodRecord.h` |
| `ModelImpostor.h` | `BakeModelImpostor()`: a flat picture of a model and its card ("Flat picture") |
| `GltfLayout.h` | `ReadGlbLayout()`: where the nodes, cameras and lights of a file stand ("Layouts") |
| `GlbContainer.h` | Splits the file into its JSON and BIN chunks and joins them again; a chunk of an unknown type is not read |
| `GltfJson.h` | Checked reads of a member: absent is the default of glTF, a wrong kind is a refusal |
| `GltfAccessor.h` | `GltfBuffers` over the BIN chunk. An accessor is opened only when every element lies inside its view; its reads then check no bounds, and copy bytes (a file need not align them) |

Only what the `.glb` itself holds is read. Refused: a buffer with a `uri` or a second buffer, a sparse accessor, an accessor without a `bufferView`, a float that is not finite.

## What a file becomes (`ModelData.h`)

- Meshes keep the order and number of the file's, so an index of the file names the same mesh; one may end up with no primitive.
- A primitive is a `MeshData` the 3D renderer takes, with its skin influences beside it (the layout of `Vertex3D` is a GPU format and does not grow for skins). Without normals it gets flat ones, so its vertices are no longer shared.
- A material is its base colour, normal, metallic-roughness, occlusion and emissive maps and its metallic, roughness, emissive and occlusion-strength factors, which the lit shaders draw with. Only `texCoord` 0 is read, so every map of a material shares the mesh's one set of UVs. `KHR_materials_emissive_strength` multiplies the factor, which is kept in 0 to 1 first, so `emissiveFactor` may pass 1; the strength is cut to `kMaxEmissiveStrength`. Images stay encoded (PNG or JPEG, told by their bytes, not by `mimeType`): decoding is the renderer side's.
- `nodes` is the whole hierarchy of the file with **every parent before its children**, so one pass composes it. This is not the file's order: whatever names a node (a skin, a channel) is remapped on import. The model import does not read a file's `scenes`; the layout reader does ("Layouts").
- A skin has at most `kMaxSkinJoints` joints, because its matrices go to a vertex shader in one block and phones and WebGL2 keep those small. A mesh and its skin meet on a node, where the influences are checked against the joints; a skin's joints stay in the file's order, since the influences index that list.
- A clip animates the translation, rotation and scale of nodes, never one whose transform is a `matrix`. Clips, skins and meshes keep the file's order.
- Refused: an `extensionsRequired` other than `MSFT_lod` (the file says it is wrong without it), an index out of range, nodes that are not a forest, an inverse bind matrix count that differs from the joints' (glTF allows more), key times that do not increase. Also a model over `kMaxModelVertices` / `kMaxModelIndices` / `kMaxModelKeys` and images that add up to more than the binary chunk (only overlapping views can): these bound the memory a small file can ask for.
- A warning, not a refusal, for what only looks different: a primitive that is not a triangle list or has no positions, morph targets, `JOINTS_1`, texture coordinates outside 0 to 1 along an axis where a texture of the primitive's material clamps, a second set of texture coordinates, an image given by `uri` or in another format, an animation of morph weights or without a node.

## Levels of detail (`GltfLods.h`)

`MSFT_lod` of a node lists the nodes that stand for it where the model is small on screen; `MSFT_screencoverage` in its `extras` gives the sizes. The node with the list is level 0. A listed node and what is below it (`ModelNode::isLowerLevel`) are never drawn, picked or collided with on their own, though their meshes are uploaded: picking, physics and the asset preview see level 0 alone.

- Of a level only the mesh and the skin are used, at the place of the level-0 node, so it is that node a clip animates.
- Refused: a node that lists itself, levels on a node that is itself a level or below one (so no list leads back), an index out of range or a member of the wrong kind.
- A warning: levels of a node without a mesh (the listed nodes stay hidden), a level with children or a transform of its own, a coverage list of the wrong length or not descending (the defaults of `GltfLods.h` are used), the extension on a material.

## Making levels (`GltfLodWriter.h`)

`MakeModelLods()` writes a `.glb` again with levels as `MSFT_lod`, their screen sizes meaning what "On the GPU" says, so a last value of 0 never drops the model.

- **The file only grows:** level 0, materials, images, skins, animations, scenes, unknown extensions and chunks stay. The levels are new meshes of the same materials over a subset of level 0's vertices, so a skin stays right, and new nodes in no scene. Morph targets are not carried.
- A cut-out or blended material is thinned card by card; an opaque two-sided one (exporters write that for ordinary solids too) only in its open or empty pieces, never a part that encloses volume. All else is simplified.
- A level hardly lighter than the one before ends a node's list; a model where no node gets one is refused.
- **The record** `asset.extras.bagiLods` says what the file held before, which is what lets these levels be made again or removed (`levels` of 1). It is untrusted, so it is held against the whole document before anything is cut (`GltfLodRecord.h`).
- **Refused:** levels of anyone else (`MSFT_lod` without a record, as after a tool that dropped it), a file changed since its levels were made, a reference that leads nowhere (it would lead into the levels).

## Collision parts (`GltfCollision.h`)

A node whose name starts with `UCX_` and has a mesh is a collision part (Unreal's convention, so authored stock models work as they are): the points of its mesh, placed by the node hierarchy, are one convex part of the model's simplified shape. The 3D convex hull collider is what builds from them (`Physics/src/Physics/Jolt/CLAUDE.md`, "3D world"). The import moves the node's `mesh` to `ModelNode::collision` and drops its skin and levels, so drawing, picking, boxes, culling and the mesh collider, which all read `mesh`, never see it, and a part does not follow a skin. A node that is a lower level of detail stays a level, whatever its name. `--check-model` counts the parts (`collisionParts`) and leaves a mesh only they use out of `vertices` and `triangles`. More than `kMaxCollisionParts` parts is a refusal, because each is a shape that contacts are found with.

## Layouts (`GltfLayout.h`)

A layout is a `.glb` that says where things stand: a level arranged in an editor such as Blender, to be made into scene nodes. `ReadGlbLayout()` is pure and apart from `ImportGlb()`: it reads the nodes of the default scene (`scenes[scene]`, else `scenes[0]`, else every root), parents first, with their local transforms, the text `extras.model`, whether there is a mesh, a perspective camera and a `KHR_lights_punctual` light. Meshes, materials, images, skins and animations are not read.

- **Names are the identity**, because a layout read again is matched by them: every node answered has one, unique, without a control character, at most `ReaderLimits::kMaxPoolStringBytes`. They stay `String`s: the pool never frees, so whoever makes nodes of them decides what is interned.
- Numbers are the file's: light colour is linear, intensity is not converted and cone angles are half angles; only the camera's field of view is turned into degrees.
- **Refused**, because no right placement can be made of it: a required extension other than `KHR_lights_punctual`, a `matrix` node, a bad name, more than `kMaxLayoutNodes` nodes, a tree deeper than a node path, a scene that starts below a root, an index out of range, a member of the wrong kind, a number that is not finite.
- **Skipped** with a line in `LayoutData::skipped`, the node still answered: an orthographic camera, a light of another type, numbers of a camera or light outside their range. Skins and animations of the file give a line each.

## Posing (`ModelPose.h`)

A pose is a local translation, rotation and scale per node. `ResetToRest()`, then any number of `SampleClip()` (each writes only what its clip animates, so a later one wins where two meet), `ComputeWorldMatrices()`, `ComputeSkinPalette()` per skin. A joint's matrix is `world[joint] * inverseBind`: the transform of the node that holds the skinned mesh is left out, as glTF says, so whoever draws a skin puts the model's own matrix before the palette and not that node's.

`BlendPose()` moves one pose toward another, optionally only the nodes of a mask (`MakeNodeMask()`: nodes by name, each with everything below it).

## Playing (`ModelAnimator.h`)

A `ModelAnimator` turns calls and time steps into a `ModelPose`. It needs only a `ModelData`, so a preview or a test plays clips without a scene. Clips are given by index (`FindClip()`), speeds are 0 or more.

- **Layers** are put over the rest pose in order. A layer covers what is below only where its clip has a channel, by its weight and inside its mask; the rest shows through and goes on moving. Layer 0 is the base and takes no mask.
- **Cross-fade:** `Play()` or `Stop()` with a `fade` mixes what the layer showed into what comes, linearly in time. The outgoing clip goes on playing; from or to no clip the fade is against what is below.
- **An interrupted fade** (`Play()` or `Stop()` while one runs) comes from the layer as it was at that moment, kept still, so nothing jumps. Not so `Play()` of the clip the layer plays already (it takes the loop and speed only, unless `restart`) and `Stop()` of a layer that is fading out: both leave the fade running, so code may call them every frame.
- A looping time wraps; a one-shot holds its last pose and `IsFinished()`.
- **Events** (`SetEvents()`: clip, seconds, name) are what `Advance()` passed: after the old time up to and including the new one, the start too in the first step of a play, both ends across a wrap; each at most once per step, in the order passed. Only a layer's current clip reports, never one that fades out or was stopped, nor a layer of weight 0. `SetTime()` is a seek and reports nothing.
- **Root motion** is off until `SetRootMotion()` names a node (`FindRootJoint()` when content names none). On, that node's movement along X and Z of the model is held at rest in the pose and `Advance()` returns it instead, loop wraps included, for whoever places the model to apply. Only the base layer walks: the two clips of its fade by their shares, a pose kept still not at all. Height and rotation stay in the pose.

## Boxes for picking (`ModelPickBounds.h`)

Picking tests boxes, not triangles, so it needs no GPU and costs little: `ComputeMeshBounds()` takes them from the vertices at rest once (a `ModelResource` is made with them) and `VisitPosedBounds()` places them in a pose by the rules of `AppendInstances()` ("On the GPU"; `ComputePosedBounds()` is the one box around them all). A joint's box holds the vertices the joint moves at all, so the boxes of two neighbours overlap where the skin blends.

**The box of every pose** (`ComputeAnimatedSkinBounds()`) is what culling takes for a skinned mesh, so that culling places no box per joint. `ModelRenderData::Create()` makes it once, where the model is uploaded, on the main thread: from the rest pose and each clip alone at its keys and halfway between them (at most `kMaxAnimatedSkinBoundsMoments` a clip, since a file is untrusted), each also as root motion from `FindRootJoint()` holds it, grown by `kAnimatedSkinBoundsMargin`. It is sampled, not proven: a turn between keys, a fade, layers that mix clips and root motion from another node can go past the samples, and the margin covers that much; a pose set by code is never seen. A model that goes further culls exactly with `exactBounds` of its `ModelRendererComponent`. The level of detail is still chosen by the box of the pose it has now.

## On the GPU (`ModelRenderData.h`)

One `ModelRenderData` per model and renderer holds the meshes and textures; everything that shows the model shares it, and `AppendInstances()` turns a pose into the `MeshInstance`s of a `Scene3D`. Release it before the renderer dies, and with textures only after `IRenderer::WaitIdle()`. Mips are built where it is made, on the main thread, and so are the images decoded there, unless `Create()` is given `DecodeModelImages()` of them, which any thread may run (`Scene/Spatial/CLAUDE.md`, "What it holds on the renderer").

Given a camera, `AppendInstances()` draws of a node with levels the one its **screen size** asks for: the share of the picture's height that the diameter of the sphere around level 0 (the world box of its primitives, in the pose) covers (`Camera3D::ScreenSize()`). That is the first level whose value of `screenSizes` the size reaches, and nothing below the last. Without a camera, as in the asset preview, it is level 0. `levelSkip` (`modelLodSkip` of the quality level) leaves out the finest ones.

**Near a threshold two levels cross-fade** (`MeshInstance::fade`, complementary), over `kLodFadeMargin` of the threshold to each side and no further than halfway to the neighbour's, so never three at once; a last value above 0 fades to nothing. The share follows the size alone: no state, so nothing flickers at a border.

- Each material of the file, and the default one, is a `MaterialResource` in memory (`Renderer/Material/CLAUDE.md`) that lives as long as the render data; a primitive's `Material` is what its `Apply()` gives, so `Material::asset` names it.
- A primitive gets only the forms its nodes ask for: skinned for a node with a skin, rigid for a node without one (and for a primitive without influences). A skinned instance takes the model's matrix and its skin's palette, a rigid one the model's matrix times its node's.
- `Opaque` ignores alpha: the tint's is 255, and so is that of an image only opaque materials show (one that a masked or blended material shows too keeps its own). `Mask` is a cutout, and one with a cutoff of 0 is `Opaque`. `Blend` has a tint alpha below 255 and writes no depth, so it is drawn after the opaque ones in list order, unsorted, and a see-through surface behind another is not cut away.
- A cutout casts a cut-out shadow (a skinned one a solid one).
- Each map is read with the wrap modes of its texture's sampler (`ModelMaterial::wraps`), per texture and not per image; as glTF says, a texture without a sampler or a mode repeats, unlike a material file's.
- One image named by a normal, metallic-roughness or occlusion map (the glTF ORM image) is one linear texture; the base colour and the emissive map are sRGB, and an image both a data and a colour map name becomes one texture of each kind.
- Images: at most `kMaxModelImageSide` a side and `kMaxModelTexels` together. One that fails or does not fit is a logged warning and its material goes without it; after one that does not fit nothing more is decoded.
- A node whose matrix mirrors (a negative determinant) shows its rigid mesh inside out: neither the import nor the renderer turns the winding round.

## Flat picture (`ModelImpostor.h`)

`BakeModelImpostor()` draws level 0 at rest from two sides, along -Z and along -X, on the CPU and gives the card that shows the two views: two crossed planes through the middle of the box. It needs no renderer and no device, so it is the same on every backend and headless; the caller decodes the base colour images.

- **No light is in the picture**, only the base colour: the card is lit as any mesh, its normals leaning up so that a high sun reaches it.
- A plane shows one picture to both its sides, so no triangle is culled by its winding. Seen from above a card is a cross.
- Skinned primitives, lower levels and collision parts are not in it.
- The model is untrusted: the work is counted before anything is drawn, and past the limit the answer is a reason, not a partial picture.

## Tests and the sample

Tests build their files with `tests/Common/GlbBuilder.h`. `tests/BECore/ModelData/sample_rig.glb` is a model to load, draw and preview: the engine's own work under its licence, written by `make_sample_glb.py` beside it, so it is changed there and never in a tool.
