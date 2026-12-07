# Model: 3D models from `.glb`

The CPU side of an animated 3D model, read from binary glTF 2.0. The reader is the engine's own, over `JsonTape`: no vendored library, the engine's types, no exceptions. The conventions of glTF (right-handed, Y up, counter-clockwise front faces) are the engine's (`Math/CLAUDE.md`), so nothing is converted.

## Untrusted bytes

A model file is content from anywhere: a bad one is a refusal with a sentence that says why, never an assert. Every length, offset and index is checked against the bytes before it is used, and nothing is allocated from a count before that.

| File | Does |
|------|------|
| `GlbContainer.h` | Splits the file into its JSON and BIN chunks; a chunk of an unknown type is skipped |
| `GltfJson.h` | Checked reads of a member: absent is the default of glTF, a wrong kind is a refusal |
| `GltfAccessor.h` | `GltfBuffers` over the BIN chunk. An accessor is opened only when every element lies inside its view; its reads then check no bounds, and copy bytes (a file need not align them) |

Only what the `.glb` itself holds is read. Refused: a buffer with a `uri` or a second buffer, a sparse accessor, an accessor without a `bufferView`, a float that is not finite.

Tests build their files with `tests/Common/GlbBuilder.h`.
