# The Emscripten SDK is installed once per machine, not into every checkout

- Version: 0.42.7
- Entry: emsdk-machine-cache
- Date: 2026-12-08
- Bump: patch

## Changed
- The submodule `external/emsdk` is gone: `python CI/scripts/setup_emsdk.py` clones and installs the pinned SDK into `~/.cache/bagi-emsdk/<version>` (Windows `%LOCALAPPDATA%\bagi-emsdk\<version>`), shared by every checkout, worker folder and game of the machine; a lock lets two runs take turns, `--where` prints the folder. The `web-*` presets take the new toolchain file `cmake/toolchains/emscripten.cmake`, which finds that folder from `EMSDK_VERSION` and stops a build folder configured with another SDK. Adapt: run `python engine/CI/scripts/setup_emsdk.py` once per machine, configure every `build/web-*` folder again with `--fresh`, and delete the old `engine/external/emsdk` folder.
- `tools/web/web_target.py` and `build_and_deploy.py` use the machine's SDK; the checkout mode of a deploy runs `setup_emsdk.py` first. Adapt: nothing.
