# Basis Universal (vendored)

Basis Universal 2.50 by Binomial (Apache-2.0, `LICENSE`, `NOTICE`; the licence texts of what it bundles in `LICENSES/`) with the Zstandard it brings (BSD 3-Clause, `zstd/LICENSE`), from https://github.com/BinomialLLC/basis_universal: tag `v2_50`, commit `9bebe16726b3a61c8c213eeee3b7cffb462ef34e`. Not edited.

- Archive: `https://github.com/BinomialLLC/basis_universal/archive/refs/tags/v2_50.tar.gz`, SHA-256 `216e49e1f4213d4bfa4afaa07527e16bac28533dddd444197d3aa19230ac130c`. GitHub may re-pack an archive; compare the files when only the sum differs.
- Taken, byte for byte: `transcoder/`, `encoder/`, `zstd/`, `LICENSE`, `NOTICE`, `LICENSES/`. Left out: the command line tool, the examples, the WebGL and Python bindings, `OpenCL/`, the shader samples, test files and prebuilt binaries, upstream's `CMakeLists.txt` and project files.

`CMakeLists.txt` of this folder is the engine's: the static targets `basisu_transcoder` (every platform), `basisu_encoder` (desktop only) and the `basisu_zstd` both stand on, built only for a target that links them (`EXCLUDE_FROM_ALL`). Includes are `<basisu/transcoder/basisu_transcoder.h>` and `<basisu/encoder/basisu_comp.h>`. There is no `CLAUDE.md` anywhere under this folder: the check scripts tell a vendored module by that.

## Pinned flags

| Targets | Flags | Why |
|---------|-------|-----|
| all | `-fno-strict-aliasing` (MSVC never assumes it), warnings off | upstream requires the first; vendored |
| `basisu_transcoder`, `basisu_encoder` | `-fno-exceptions` (`/EHs-c-`) | the engine has none, and neither library throws |
| `basisu_encoder` | `qoi_*=basisu_qoi_*` | a static SDL_image defines the same QOI functions, and a program may link both |
| `basisu_transcoder` | `BASISD_SUPPORT_*`, PUBLIC | the headers change with them, so every includer has to agree |
| `basisu_zstd` | `zstd/zstd.c` where the encoder is built, else `zstd/zstddeclib.c` | one Zstandard object in a program that links both libraries; a desktop program that only transcodes carries the compressor too unless its linker drops it |

KTX2 with Zstandard, UASTC, ASTC, BC7 and ETC2 are on; DXT, PVRTC, ATC, FXT1 and EAC RG11 are off. UASTC HDR and XUASTC are on although nothing uses them: 2.50 does not compile without either (the XBC7 decoder, always included, needs the types of XUASTC, and XUASTC needs helpers of UASTC HDR). Try them off again after an update.

## Platforms

macOS builds both libraries, the web (the pinned Emscripten SDK) the transcoder. Android and Windows have not been built.

## Update

Replace `transcoder/`, `encoder/`, `zstd/`, `LICENSES/`, `LICENSE` and `NOTICE` with the same ones of the new tag and edit nothing in them. Then read the diff of upstream's `CMakeLists.txt` for new library sources, flags and definitions, look for new third-party files under `encoder/`, and update this file and the rows in `THIRD_PARTY_NOTICES.md`.
