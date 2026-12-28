# Program output can no longer crash or hang the terminal

- Version: 1.89.13
- Entry: libvterm-hostile-output
- Date: 2026-12-28
- Bump: patch

## Changed
- What a program prints in a chat's terminal can no longer crash or hang the editor or write over its memory: long parameter lists, a repeated character with nothing to repeat, a cursor restored after the panel shrank, a cut title and endless combining marks. The vendored `libvterm` is patched; `external/libvterm/CMakeLists.txt` lists each fix.
- A terminal title is kept up to 1024 bytes.
- A fuzz target `TerminalOutput` replays such output in every test run.
