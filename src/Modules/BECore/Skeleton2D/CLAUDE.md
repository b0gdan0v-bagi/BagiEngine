# Skeleton2D

The engine's own 2D skeletal animation: reflected data, a validator for untrusted files and a pure runtime (no scene, renderer, GPU or clock; one thread). Later stages draw it and put it in the scene; this folder only computes.

| File | Does |
|------|------|
| `SkeletonData.h/.cpp` | the format (reflected plain structs, `SkeletonLimits`) and the lookups by name |

## Conventions

- **Names** carry the prefix `Skeleton` (`Slot`, `Bone` and `Skin` are nested names elsewhere); the structs of the data live together in `SkeletonData.h`, as `Particles/ParticleEffect.h` does. `BE_CLASS` gives a struct a vptr, so none is an aggregate: make one by default construction and assign the fields.
- **Space and units:** the engine's 2D scene (`Math/CLAUDE.md`, "3D conventions"): +Y down, a positive angle turns +X toward +Y (clockwise on screen). Data angles are degrees, the maths inside is radians; a world transform is an `Affine2D`.
- **Untrusted input:** a skeleton file is content from anywhere; a bad one is a refusal with a short sentence, never an assert (`Model/CLAUDE.md`, "Untrusted bytes").
- **Zero allocations in a steady frame:** the runtime objects size their arrays at construction.
- No code here is taken from, or checked against, a third-party skeleton runtime; every transform rule is pinned by numbers computed by hand.

## The format (`SkeletonData`)

`name`, `bones`, `slots`, `skins`, `clips`. The field names are the format (no underscore, so they are the attributes and elements of the file): importers write them. A file is `<root><skeleton name="..."><bones><item .../></bones>...</skeleton></root>`; every field is optional, the defaults are the setup values of an upright bone.

- **Bones** are in one array, a parent before its children (`parent` -1 is a root). The setup pose is the bone's own fields (`x`, `y`, `rotation`, `scaleX`, `scaleY`, `shearX`, `shearY`, `inherit`).
- **Slots** are the draw order, first is behind; a slot sits on a bone, has a colour (straight alpha), a blend mode and the name of its setup attachment.
- **Attachments** are `Region` (a box in the slot bone's space) or `Mesh` (`uvs`, `triangles`, and `positions` or weighted `influences`). `sprite` names a `TextureLibrary` entry, so the data holds no path and the picture is resolved at draw time. A mesh's `uvs` are 0..1 over the sprite's own rect.
- **Skins:** skin 0 is the default skin; the others hold entries for some slots only and win over it for those.
- **Clips hold offsets from the setup pose:** rotate, translate and shear ADD to the setup value, scale MULTIPLIES it, so a bone with no timeline stays at rest and an importer copies values without a rebase.
- **Keys:** a `SkeletonKey` holds up to four values (`v0` to `v3`: a rotation uses one, a translate, scale or shear two, a colour four as 0..255 floats), and ONE `curve` for all of them. The bezier controls belong to the segment that STARTS at the key, normalised to it (x over time, y over value). The values are not named `a` to `d` because the generated `Deserialize` has a parameter `d`, which a field of that name would hide.
- **`SkeletonLimits`** are named constants (bones 256, slots 512, skins 64, clips 256, keys per file 2^20, vertices per mesh 4096, influences per vertex 4, a name 64 bytes, a duration 3600 s). The validator refuses over them, so they bound what a loader allocates.
- `FindBone`, `FindSlot`, `FindSkin` and `FindClip` are linear lookups for tools and set-up code; frame code keeps indices.

Tests: `tests/BECore/SkeletonDataTest.cpp`; `tests/BECore/SkeletonTest/SkeletonTestData.h` builds the skeleton every later test uses.
