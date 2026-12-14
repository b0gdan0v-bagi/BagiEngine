# tools/skeleton

Offline converters into the engine's `*.skeleton.xml` (`src/Modules/BECore/Skeleton2D/CLAUDE.md`, "The format"). Standard library only, Python 3.10+; the engine does not use them.

| File | Purpose |
|------|---------|
| `skeleton_xml.py` | the format as dataclasses, its limits, checks and the XML writer; no source format in it, so every importer writes through it |
| `spine_import.py` | the Spine JSON export (`Converter`, `main(argv)`) |
| `tests/` | pytest (`.venv/bin/python -m pytest tools/skeleton/tests`), `fixtures/*.json` written by hand and `expected/*.skeleton.xml` |

```bash
python3 engine/tools/skeleton/spine_import.py <export.json> -o <name>.skeleton.xml [--sprite-prefix <text>] [--check]
```

The skeleton's `name` is `<name>`. The sprite names it draws are printed to stdout: the data holds no path, so the game adds them to its `TextureLibrary`. `--sprite-prefix` keeps two characters apart, because those names are global. `--check` writes nothing and exits 1 when the file differs. Exit 0, 1 (a refusal or a difference), 2 (a bad command line, a file that cannot be read or written).

## Licence

The converter is written from the public description of the JSON export format (`https://esotericsoftware.com/spine-json-format`) and nothing else. **Never open, read or copy `spine-runtimes` source** or a converter built from it, and never put Spine's example projects or exports into the repository: every fixture is written by hand.

## Rules

- **Nothing is lost silently:** what the format cannot hold is one `warning: <where>: <what>` line per thing. What cannot be read, or what `ValidateSkeleton` or the XML reader would refuse, is one `error:` line and no file (`skeleton_xml.py` mirrors their limits; `tests/test_agree_with_engine.py` compares them and the field defaults with the headers).
- **A value equal to its default is left out**, or a long clip would not fit the reader's size limit.
- **Numbers are pinned independently of the converter:** ctest `BagiSpineImport.<fixture>` holds each fixture to its expected file, and `tests/BECore/SkeletonSpineImportTest.cpp` loads those files with the engine's loader and compares vertices worked out in Spine's space. A change of the output changes the expected file in the same commit.

## The mapping

- **Space:** Spine is +Y up with counter-clockwise degrees, the engine +Y down with clockwise ones. One reflection converts: `(x, y)` to `(x, -y)`, every angle (`rotation`, `shearX`, `shearY`) negated; lengths, sizes and scales stay.
- **Versions:** 3.8 to 4.2; a newer or missing one is a warning and is read as 4.x, an older one is refused.
- **Transform modes** (`transform`, in 4.2 `inherit`): the `...OrReflection` ones become `NoRotation` and `NoScale`, which keep a reflection from above, so they warn under a negative scale. A bone that is active only with its skin is always active, and warns.
- **Skins:** the engine's fallback is skin 0, so `default` is moved there, or made empty.
- **Attachments** are named by their placeholder key, which is what slots name; `path`, else `name`, else the key is the sprite.
- **Meshes:** `uvs` are top-left, v down in both formats, so they are not reflected, and triangles keep their winding (no renderer culls faces). A mesh is weighted when `vertices` holds more numbers than `uvs`. The engine takes a limited number of bones per vertex, so the smallest weights are dropped with a warning and the rest scaled to add up to 1. A `linkedmesh` gets a copy of its parent's geometry (same slot, the skin it names), with its own sprite and colour.
- **Warned and dropped:** IK, transform, path and physics constraints, the two-colour tint, the `screen` blend (drawn as normal), bounding box, path, point, clipping and unknown attachment types, a `sequence` (the still sprite is used), unknown top-level keys.
