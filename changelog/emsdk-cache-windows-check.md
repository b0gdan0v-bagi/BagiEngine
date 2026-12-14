# Web builds on a Windows host: the configure takes the engine's venv

- Version: 0.49.7
- Entry: emsdk-cache-windows-check
- Date: 2026-12-12
- Bump: patch

## Changed
- A web (or Android) configure on a Windows host looks for the engine's venv at `.venv/Scripts/python.exe` (`CMAKE_HOST_WIN32`), not at the POSIX path: `WIN32` names the target there, so the configure took the system Python before. `test_cmake_web`'s toolchain-input test reads the paths of `build.ninja` in either slash form. The machine-wide Emscripten SDK (`setup_emsdk.py`) and the web job's browser smoke are checked on Windows 11 (`.claude/rules/build-project.md`).
