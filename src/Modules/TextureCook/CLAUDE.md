# TextureCook: cooked textures

A tool of the machine that makes the content: it needs the Basis Universal encoder, so it is a desktop module and no app executable links it (`EXCLUDE_FROM_ALL`: built for what links it). The reader is part of the app: `CoreSDL/CookedTexture.h`.

## The file

`<picture>.ktx2` beside the picture (`CookedTexturePath()`: the whole name stays, so `a.png` and `a.jpg` do not share one). KTX2 with UASTC LDR 4x4, Zstandard supercompression, the sRGB transfer function, straight alpha and the mip chain. The levels are `MipChain`'s, given to the encoder, not the encoder's own filter: a cooked picture and the picture itself are filtered alike.

Two keys of the engine are in its key-value data:

- `BagiSource`: the source key, `CookedSourceKey()`: the cook version, the mip limit, and the size and SHA-256 of the picture's file. A file is current only while its key is what the picture and its settings give now, so a changed picture never shows an old cooked one. **Raise `kTextureCookVersion` when the cook starts to write something else**, and cook `tests/WebGl/CookedSample` again (`BagiTextureCook tests/WebGl/CookedSample`): the raise makes its `.ktx2` stale and no desktop test sees it.
- `BagiDigest`: the SHA-256 of the whole file with these characters taken as zeros, written last by `SealCookedTexture()`.

The reader refuses a file without these keys and one whose digest differs, before the transcoder sees it: a damaged or foreign file is an error text. Without the check a damaged block can reach an `assert` of the transcoder, which is compiled in wherever the engine's own are.

A level smaller than a block, or with a side that is no multiple of 4, is padded by the encoder with its edge texels.

## Using it

`EncodeCookedTexture()` (`TextureCook/TextureEncoder.h`) takes the pixels, their `MipChain` and the source key. `CookedTexture::Open()` then `ReadBlocks()` (`BlockImage`, a `TextureBlockFormat`) or `ReadRgba()`; neither gives more levels than the file has.

## The folder cook

```bash
cmake --build --preset macos-debug --target BagiTextureCook
build/macos-debug/bin/BagiTextureCook engine . [--force]   # an app, from its root; the engine alone: `.`
```

The roots are content roots, the lowest layer first; the pictures the texture loaders read under each `<root>/assets/` are cooked (`CookTextureFolders()`, `TextureCook/TextureFolderCook.h`). Nothing runs it: an app runs it before an export, and whether it commits the cooked files is its choice.

- **The library** is `config/TextureLibrary.xml` of the highest root that has one, as an app's file wins at run time. It says a picture's mip limit and, with `compress="false"`, that it stays as it is.
- **Stays RGBA8**, reported with the reason: opted out, or a side that is no multiple of 4 (WebGL and Direct3D take block textures of whole blocks only).
- **Only its own files** (a KTX2 with `BagiSource`, `HasCookedSourceKey()`) are written over or removed. It removes one whose picture is gone or stays RGBA8 now; a foreign file in the place of a cooked one fails that picture.
- A file whose key is current is left alone; a damaged one is cooked again. A write goes through a temporary file and a rename.
- Exit 0; 1 when a picture failed (the others are cooked); 2 for bad arguments, a root or a library that cannot be read.

## The environment cook

The same program cooks the skies of the 3D lighting (`CookEnvironments()`, `TextureCook/EnvironmentCook.h`, called by `CookTextureFolders()` after the pictures; the file, the contract and the bake: `BECore/Renderer/Environment/CLAUDE.md`). Under each `<root>/assets/`:

- `*.hdr` is an equirectangular Radiance image (twice as wide as high, at most 8192 wide).
- `*.skybox.xml` is `<skybox px="a.png" nx="b.png" py="c.png" ny="d.png" pz="e.png" nz="f.png"/>`: six faces in the OpenGL cube map orientation, each a square PNG or JPEG (read as sRGB, decoded to linear; at most 2048 a side) or a `.hdr`, all of one size. A path is relative to the file and stays below it (no `..`, no absolute path). A missing, unreadable or odd-sized face is a `Failed` line that names it.

Each becomes `<source>.env` beside it (`CookedEnvironmentPath()`). The key is `EnvironmentSourceKey()` of the bytes of every file the source reads (a skybox: its XML, then the six faces), so a changed face cooks again. The rules are those of "The folder cook": a current file is `UpToDate`, `--force` cooks again, a file in the place that is not the cook's own (`HasEnvironmentSourceKey()`) fails its source and is left, an `.env` whose source is gone is `Removed`, a source that fails (unreadable, not twice as wide as high, a bake refusal) is a `Failed` line with the reason and the others go on. A sky smaller than the default has fewer levels (a 16 x 8 sky has five). `TextureLibrary.xml` has no say, and `KeptRgba8` is not used.

The loader is `LoadEnvironmentTexture()` for `EnvironmentComponent`: it trusts an `.env` as the cook wrote it and never reads the source, so a release ships the `.env` alone; a missing one is one error that names this tool, and the scene draws with the flat ambient light. An `.env` is generated: the app decides whether to commit it, as it does the `.ktx2` files. A sky is baked on the CPU, which takes seconds for 1024 wide in a Debug build.
