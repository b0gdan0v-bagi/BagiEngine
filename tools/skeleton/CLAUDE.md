# tools/skeleton

Offline converters into the engine's `*.skeleton.xml` (`src/Modules/BECore/Skeleton2D/CLAUDE.md`, "The format"). Standard library only, Python 3.10+; the engine does not use them.

| File | Purpose |
|------|---------|
| `skeleton_xml.py` | the format as dataclasses, its limits, checks and the XML writer; no source format in it, so every importer writes through it |
| `import_cli.py` | the command line every importer shares, how a run reports and writes (`run`), and how finely a curve is baked |
| `json_reads.py` | typed reads of parsed JSON and `Warnings`, for every importer |
| `spine_import.py` | the Spine JSON export: bones, slots, skins (`Converter`, `main(argv)`) |
| `spine_clips.py` | its animations (`ClipConverter`) |
| `gltf_file.py` | checked reads of a binary glTF 2.0 file (`.glb`): the document and its accessors; untrusted input, refused by one sentence |
| `gltf_import.py` | a `.glb`: CLI, meshes into attachments (`Converter`, `main(argv)`) |
| `gltf_parts.py` | a node's `extras`, and those attachments into slots and skins (`assemble`) |
| `gltf_rig.py` | its bones: which nodes, their frames, where each is at a pose of the nodes (`Rig`) |
| `gltf_clips.py` | its animations (`ClipConverter`) |
| `gltf_math.py` | 3D affine transforms and the 2D maps of the bones |
| `make_sample_skeleton.py` | writes the engine's sample skeleton (`[--check]`; see "The sample") |
| `tests/` | pytest (`.venv/bin/python -m pytest tools/skeleton/tests`), `fixtures/*.json` written by hand, `fixtures/*.glb` built by `make_gltf_fixtures.py`, and `expected/*.skeleton.xml` |

```bash
python3 engine/tools/skeleton/spine_import.py <export.json> -o <name>.skeleton.xml [--sprite-prefix <text>] [--check]
python3 engine/tools/skeleton/gltf_import.py <model.glb> -o <name>.skeleton.xml [--scale <units per metre>] [--sprite-prefix <text>] [--check]
```

The skeleton's `name` is `<name>`. The sprite names it draws are printed to stdout: the data holds no path, so the game adds them to its `TextureLibrary`. `--sprite-prefix` keeps two characters apart, because those names are global. `--check` writes nothing and exits 1 when the file differs. Exit 0, 1 (a refusal or a difference), 2 (a bad command line, a file that cannot be read or written).

## The sample

A puppet with an atlas of its own drawing (no third-party art), to look at and to test against: `assets/skeleton/puppet.skeleton.xml`, `assets/skeleton/puppet.png` and the sprite entries that name its parts, `docs/guide/examples/skeleton/config/TextureLibrary.xml` (the engine ships no library, a game brings its own). **None of the three is edited by hand:** change the script and run it (ctest `BagiSkeletonSample`).

## Licence

The Spine converter is written from the public description of the JSON export format (`https://esotericsoftware.com/spine-json-format`) and nothing else. **Never open, read or copy `spine-runtimes` source** or a converter built from it, and never put Spine's example projects or exports into the repository: every fixture is written by hand.

The glTF converter is written from the Khronos glTF 2.0 specification. No script that runs inside Blender (`import bpy`) is part of it and no exporter source was read; its fixtures are built by `tests/make_gltf_fixtures.py`.

## Rules

- **Nothing is lost silently:** what the format cannot hold is one `warning: <where>: <what>` line per thing. What cannot be read, or what `ValidateSkeleton` or the XML reader would refuse, is one `error:` line and no file (`skeleton_xml.py` mirrors their limits; `tests/test_agree_with_engine.py` compares them and the field defaults with the headers).
- **A value equal to its default is left out**, or a long clip would not fit the reader's size limit.
- **Numbers are pinned independently of the converters:** ctests `BagiSpineImport.<fixture>` and `BagiGltfImport.<fixture>` hold each fixture to its expected file, and the engine's loader reads those files in `tests/BECore/`: `SkeletonSpineImportTest.cpp` compares vertices worked out in Spine's space, `SkeletonGltfImportTest.cpp` what the engine's model reader and poser make of the same `.glb`. A change of the output changes the expected file in the same commit.

## The Spine mapping

- **Space:** Spine is +Y up with counter-clockwise degrees, the engine +Y down with clockwise ones. One reflection converts: `(x, y)` to `(x, -y)`, every angle (`rotation`, `shearX`, `shearY`) negated; lengths, sizes and scales stay.
- **Versions:** 3.8 to 4.2; a newer or missing one is a warning and is read as 4.x, an older one is refused.
- **Transform modes** (`transform`, in 4.2 `inherit`): the `...OrReflection` ones become `NoRotation` and `NoScale`, which keep a reflection from above, so they warn under a negative scale. A bone that is active only with its skin is always active, and warns.
- **Skins:** the engine's fallback is skin 0, so `default` is moved there, or made empty.
- **Attachments** are named by their placeholder key, which is what slots name; `path`, else `name`, else the key is the sprite.
- **Meshes:** `uvs` are top-left, v down in both formats, so they are not reflected, and triangles keep their winding (no renderer culls faces). A mesh is weighted when `vertices` holds more numbers than `uvs`. The engine takes a limited number of bones per vertex, so the smallest weights are dropped with a warning and the rest scaled to add up to 1. A `linkedmesh` gets a copy of its parent's geometry (same slot, the skin it names), with its own sprite and colour.
- **Warned and dropped** (the setup parts; for animations see "Spine clips"): IK, transform, path and physics constraints, the two-colour tint, the `screen` blend (drawn as normal), bounding box, path, point, clipping and unknown attachment types, a `sequence` (the still sprite is used), unknown top-level keys.

## Spine clips

Offsets from the setup pose in both formats, so only the reflection applies to them. 3.8 turns the shortest way between two keys, so its rotations are unwrapped; 4.x ones are kept as written. A 3.8 curve is one, normalised to its segment; a 4.x one is absolute (seconds, the value's unit) and per value, so it is reflected, then normalised.

- **One curve a key** is the engine's limit, while Spine has one per value and splits timelines (`translatex`, `rgb` and `alpha`). The keys are the union of the values' times. A value that does not change over a stretch asks nothing; when the others agree (stepped, linear, or one Bezier over exactly that stretch) the key holds that curve. Anything else is **baked** into linear keys with a warning, ending in a stepped key just before a jump, so the jump stays one. A very steep start of a curve is only as close as the baking rate allows.
- **Before its first key** Spine shows the setup and the engine holds the first key, so a bone or colour timeline that starts late gets a setup key at 0. Attachment and draw order timelines need none.
- **The duration** is the latest time anywhere in the animation, what is dropped included, so a loop keeps its length.
- **Warned and dropped:** deform and attachment timelines, IK, transform, path and physics ones, `inherit`, unknown ones, the dark colour of a two-colour timeline, the sound of an event.

## glTF

### A file from Blender

Draw the rig flat in the front view (X right, Z up), one mesh object per part, and export glTF Binary with **Custom Properties** on (+Y up, the default). A part follows its bones by vertex weights (a rigid one: all vertices on one bone) or by bone parenting. Its **object** custom properties (mesh data ones are not read):

| Property | Value | Without it |
|----------|-------|------------|
| `slot`, `attachment` | text: parts of one slot are its alternatives | the object's name |
| `skin` | text; a skin holds only what it changes over `default` | `default` |
| `sprite` | text, the `TextureLibrary` name before `--sprite-prefix` | the name of the base colour image, else the attachment's |
| `order` | number; the larger, the nearer to the front | 0 |
| `hidden` | bool or number: in its skin, but not what the slot starts with | shown |
| `blend` | `normal`, `add`, `multiply` | `normal` |

- **A slot** starts with its first part (in the file's node order) of `default` that is not hidden, else of any skin, else with nothing. That part, else the slot's first, gives the slot its bone (the one that moves it the most), its `order` and `blend` (another part's when it says none; parts that differ warn) and its depth.
- **Draw order:** by `order`, then by the depth of that part at rest (move a part toward the viewer to draw it in front), then node order.
- **Colour** of an attachment is the material's base colour factor, converted to sRGB.
- **Warned and dropped:** vertex colours, shape keys (morph targets), primitives that are not triangles, a mesh no bone moves; a UV outside 0 to 1 is warned, a sprite does not repeat.

### The mapping

- **Space:** the rig is drawn in the XY plane, +Y up, seen from +Z (in Blender the front view, exported with +Y up). A point is `scale * (x, -y)` and an angle is negated; `--scale` is engine units per metre.
- **Bones** are the joints of the glTF skins, parents first; a bone's parent is the nearest joint above its node, and the nodes between (an armature, empties) count through their transforms. glTF marks bones in no other way, so a file without a skin is refused.
- **The frame of a bone** comes from the bind pose alone: its place there, its x axis along the joint's local +Y (where Blender's bones point), no scale. The bone then moves as the skin does (`joint matrix * inverse bind matrix`), with the depth dropped. So the roll of a bone and the scale of an armature show nowhere, and a rest pose that differs from the bind pose becomes the setup pose. A turn out of the drawing plane is a warning.
- **Meshes:** every part is a `Mesh` (a quad is one of four vertices). A skinned one gives each vertex in the bind frame of each bone that moves it, whatever the transform of its own node (glTF ignores it). One without a skin under a bone (bone parenting) is unweighted on that bone, where the rest pose puts it; under no bone it is skipped. Each primitive is a part (`#<n>` is added to the slot and attachment names after the first). A bone-parented part that shares a slot of another bone is written with influences of its own bone. UVs stay (v down in both), and winding.
- **Refused:** sparse accessors, a `uri`, any required extension (so no Draco compression), a mesh without UVs, a vertex without a weight, a setup scale of 0.

### Clips of a glTF file

glTF animates nodes in 3D, each value apart, so every bone is sampled: at the key times of the nodes its local map comes from (its own and those up to its parent bone; a root: all above) and at places between them. The values are offsets from the setup.

- **The curve of a stretch,** per channel: nothing moves = one key (stepped when the value jumps at the end); on a line = linear; anything else (cubic splines, the shear of an uneven scale above a turned node) is baked into linear keys, ending in a stepped key just before a jump. Then keys that a line between their neighbours gives are dropped, and a channel that stays at the setup is left out.
- **Angles** go on past a half turn as the source turns, and a scale through zero comes out as one negated axis, not as a half turn: both decide what the engine does between two keys.
- **A clip** is named by the animation, else `clip<n>`; it lasts to the latest key or event, dropped channels included, so a loop keeps its length.
- **Events:** glTF has none. They are `animations[i].extras.events`, a list of `{time, name, int, float, string}` or a text holding that JSON (what Blender's property editor can type into a custom property of the action). They live in the source file: a hand edit of the written XML is lost at the next conversion.
- **Not in glTF:** animation of the attachment, the draw order or the colour of a slot.
- **Warned and dropped:** morph target weights, an animated node that moves no bone (the own animation of a mesh object is one: animate a bone), motion in depth.

## Unconfirmed against a real export

No Blender was at hand: that object custom properties arrive as node `extras`, those of an action as animation `extras`, and that an armature exports as a skin with no further option is to be checked with a real export.

No export of Spine was at hand, and the public page describes only older spellings. Read tolerantly, to be checked with a real one: the 4.x keys (`value`, `rgba`, `rgb`, `alpha`, `rgba2`, `rgb2`, an omitted `alpha` value as 0), and a 4.x curve's control times being seconds (the page says frames; they would be refused as outside their segment).
