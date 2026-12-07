# Model: 3D models from `.glb`

The CPU side of an animated 3D model, read from binary glTF 2.0. The reader is the engine's own, over `JsonTape`: no vendored library, the engine's types, no exceptions. The conventions of glTF (right-handed, Y up, counter-clockwise front faces) are the engine's (`Math/CLAUDE.md`), so nothing is converted.

A game loads one as a `ModelResource` through `ResourceManager` (`ModelLoader`, any `.glb` path, also `LoadAsync`); `ImportGlb()` is the same without files and services. A file that does not load is a `Failed` resource with no content and one log line that says why.

## Untrusted bytes

A model file is content from anywhere: a bad one is a refusal with a sentence that says why, never an assert. Every length, offset and index is checked against the bytes before it is used, and nothing is allocated from a count before that. The sentence is one short line, so text of the file in it is cut (`UIText::Excerpt`). Fuzzed by `Glb` (`tests/Fuzz/CLAUDE.md`).

| File | Does |
|------|------|
| `GltfImport.h` | `ImportGlb()`: the whole file into `ModelData`; the materials and images in its `.cpp`, the meshes in `GltfMeshes.cpp`, nodes and skins in `GltfSkeleton.cpp`, clips in `GltfAnimations.cpp` |
| `GlbContainer.h` | Splits the file into its JSON and BIN chunks; a chunk of an unknown type is skipped |
| `GltfJson.h` | Checked reads of a member: absent is the default of glTF, a wrong kind is a refusal |
| `GltfAccessor.h` | `GltfBuffers` over the BIN chunk. An accessor is opened only when every element lies inside its view; its reads then check no bounds, and copy bytes (a file need not align them) |

Only what the `.glb` itself holds is read. Refused: a buffer with a `uri` or a second buffer, a sparse accessor, an accessor without a `bufferView`, a float that is not finite.

## What a file becomes (`ModelData.h`)

- Meshes keep the order and number of the file's, so an index of the file names the same mesh; one may end up with no primitive.
- A primitive is a `MeshData` the 3D renderer takes, with its skin influences beside it (the layout of `Vertex3D` is a GPU format and does not grow for skins). Without normals it gets flat ones, so its vertices are no longer shared.
- A material is its base colour and normal map; metallic, roughness, emissive and occlusion are not read. Images stay encoded (PNG or JPEG, told by their bytes, not by `mimeType`): decoding is the renderer side's.
- `nodes` is the whole hierarchy of the file with **every parent before its children**, so one pass composes it. This is not the file's order: whatever names a node (a skin, a channel) is remapped on import. A file's `scenes` are not read.
- A skin has at most `kMaxSkinJoints` joints, because its matrices go to a vertex shader in one block and phones and WebGL2 keep those small. A mesh and its skin meet on a node, where the influences are checked against the joints; a skin's joints stay in the file's order, since the influences index that list.
- A clip animates the translation, rotation and scale of nodes, never one whose transform is a `matrix`. Clips, skins and meshes keep the file's order.
- Refused: any `extensionsRequired` (the file says it is wrong without it), an index out of range, nodes that are not a forest, an inverse bind matrix count that differs from the joints' (glTF allows more), key times that do not increase. Also a model over `kMaxModelVertices` / `kMaxModelIndices` / `kMaxModelKeys` and images over overlapping bytes: these bound the memory a small file can ask for.
- A warning, not a refusal, for what only looks different: a primitive that is not a triangle list or has no positions, morph targets, `JOINTS_1`, texture coordinates outside 0 to 1 (engine textures clamp), a second set of texture coordinates, an image given by `uri` or in another format, an animation of morph weights or without a node.

## Posing (`ModelPose.h`)

A pose is a local translation, rotation and scale per node. `ResetToRest()`, then any number of `SampleClip()` (each writes only what its clip animates, so a later one wins where two meet), `ComputeWorldMatrices()`, `ComputeSkinPalette()` per skin. A joint's matrix is `world[joint] * inverseBind`: the transform of the node that holds the skinned mesh is left out, as glTF says, so whoever draws a skin puts the model's own matrix before the palette and not that node's.

## Tests and the sample

Tests build their files with `tests/Common/GlbBuilder.h`. `tests/BECore/ModelData/sample_rig.glb` is a model to load, draw and preview: the engine's own work under its licence, written by `make_sample_glb.py` beside it, so it is changed there and never in a tool.
