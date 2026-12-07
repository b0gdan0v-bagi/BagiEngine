# Box2D (vendored)

Box2D 3.2.0 by Erin Catto (MIT, `box2d/LICENSE`) from https://github.com/erincatto/box2d: tag `v3.2.0`, commit `178495ba35695aefe9c321e569d2277f06db3b90`. Not edited.

- Archive: `https://github.com/erincatto/box2d/archive/refs/tags/v3.2.0.tar.gz`, SHA-256 `ffec747b27a2267016f8d0240d658c82d187fb2271fa0f69fcbe53fbc067180d`. GitHub may re-pack an archive; compare the files when only the sum differs.
- Taken into `box2d/`, byte for byte: `CMakeLists.txt`, `LICENSE`, `README.md`, `include/`, `src/`, `shared/determinism.c`, `shared/determinism.h`. Left out: samples, tests, benchmarks, docs, `extern/` (other licences, nothing of it is built) and the dotfiles.

`CMakeLists.txt` of this folder is the engine's: it builds the static target `box2d` through upstream's own CMake file. There is no `CLAUDE.md` anywhere under this folder: the check scripts tell a vendored module by that.

## Update

Replace `box2d/` with the same files of the new tag and edit nothing in it. Then update this file and the row in `THIRD_PARTY_NOTICES.md`, and read upstream's `CMakeLists.txt` for new options the wrapper has to pin. `shared/determinism.h` holds upstream's reference hash of its determinism scene, so it comes from the same tag as the library.
