# Model: 3D models from `.glb`

The CPU side of an animated 3D model, read from binary glTF 2.0. The reader is the engine's own, over `JsonTape`: no vendored library, the engine's types, no exceptions. The conventions of glTF (right-handed, Y up, counter-clockwise front faces) are the engine's (`Math/CLAUDE.md`), so nothing is converted.

## Untrusted bytes

A model file is content from anywhere: a bad one is a refusal with a sentence that says why, never an assert. Every length, offset and index is checked against the bytes before it is used, and nothing is allocated from a count before that.

| File | Does |
|------|------|
| `GltfImport.h` | `ImportGlb()`: the whole file into `ModelData`; the materials and images in its `.cpp`, the meshes in `GltfMeshes.cpp` |
| `GlbContainer.h` | Splits the file into its JSON and BIN chunks; a chunk of an unknown type is skipped |
| `GltfJson.h` | Checked reads of a member: absent is the default of glTF, a wrong kind is a refusal |
| `GltfAccessor.h` | `GltfBuffers` over the BIN chunk. An accessor is opened only when every element lies inside its view; its reads then check no bounds, and copy bytes (a file need not align them) |

Only what the `.glb` itself holds is read. Refused: a buffer with a `uri` or a second buffer, a sparse accessor, an accessor without a `bufferView`, a float that is not finite.

## What a file becomes (`ModelData.h`)

- Meshes keep the order and number of the file's, so an index of the file names the same mesh; one may end up with no primitive.
- A primitive is a `MeshData` the 3D renderer takes, with its skin influences beside it (the layout of `Vertex3D` is a GPU format and does not grow for skins). Without normals it gets flat ones, so its vertices are no longer shared.
- A material is its base colour and normal map; metallic, roughness, emissive and occlusion are not read. Images stay encoded (PNG or JPEG, told by their bytes, not by `mimeType`): decoding is the renderer side's.
- Refused: any `extensionsRequired` (the file says it is wrong without it), an index out of range. Also a model over `kMaxModelVertices` / `kMaxModelIndices` and images over overlapping bytes: the two bound the memory a small file can ask for.
- A warning, not a refusal, for what only looks different: a primitive that is not a triangle list or has no positions, morph targets, `JOINTS_1`, texture coordinates outside 0 to 1 (engine textures clamp), a second set of texture coordinates, an image given by `uri` or in another format.

Tests build their files with `tests/Common/GlbBuilder.h`.
