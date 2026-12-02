# Windows: the build needs Visual Studio (vs_env.py, vswhere) and a hand wrapper; no clean VS Code pipeline

- Version: 0.33.0
- Entry: windows-build-pipeline-vscode
- Date: 2026-12-02
- Bump: minor

## Added
- `cmake/toolchains/windows.cmake`: the Windows presets find the MSVC libraries and the Windows SDK themselves, so they configure and build from any shell with LLVM and Ninja in `PATH`, with no Visual Studio IDE and no developer prompt. `ENGINE_VC_TOOLS_DIR`, `ENGINE_WINDOWS_SDK_DIR` and `ENGINE_WINDOWS_SDK_VERSION` name others. Adapt: configure an existing Windows build folder once with `--fresh`.

## Breaking
- The presets `windows-vs2022*`, `CI/scripts/vs_env.py` and `CI/setup_vs.bat` are gone. Adapt: take the presets that inherit a `windows-vs2022*` one out of the game's `CMakePresets.json` and call `cmake` directly where a script called `vs_env.py`.
