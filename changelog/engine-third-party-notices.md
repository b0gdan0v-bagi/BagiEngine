# Third-party notices are complete for desktop, web, Android and headless builds

- Version: 0.37.3
- Entry: engine-third-party-notices
- Date: 2026-12-05
- Bump: patch

## Added
- The Vulkan loader ships with its licence texts (`external/Vulkan-Loader/LICENSE.txt`, upstream byte for byte, and `LICENSE-parts.txt` for the MIT and HPND parts compiled into it) and the version of each vendored binary in `THIRD_PARTY_NOTICES.md`. Adapt: nothing; a game's notices file picks the rows up on its next build.
- A web build's notices carry the Emscripten runtime, musl, the LLVM runtimes and dlmalloc, from committed copies in `web/licenses/`; these rows go only into a web build's file. Adapt: nothing for a game built with `be_add_*`.
- A headless executable (`be_add_headless_executable`: the room server and the engine's tools) writes `<Name>.notices.txt` next to it, and the room server image carries it as `/app/THIRD_PARTY_NOTICES.txt`. Adapt: a game's own Dockerfile of a headless server copies `<Name>.notices.txt` the same way.
- `THIRD_PARTY_NOTICES.md` has an "Android builds" section: what an APK holds beyond its notices file (the NDK's libc++, libc++abi, libunwind, compiler-rt, bionic's start objects, cpufeatures in a debug APK, SDL's Java code and icon) and where their licence texts are. Adapt: a game releasing an APK points to that section (`NEW_GAME.md`).

## Changed
- A row without a licence file reads "no licence file is included for this component" in the notices file players get, instead of a note addressed to the owner. Adapt: nothing.
- `check_third_party_notices.py` checks a row's licence file even when the row's path is a submodule that is not checked out. Adapt: a game's notices row must name a licence file that exists in its checkout.
