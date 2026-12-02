# Windows is a second-class development platform: the build, tests, editor, web build and agents are checked on macOS only

- Version: 0.33.1
- Entry: windows-dev-parity
- Date: 2026-12-02
- Bump: patch

## Added
- `OpenFileStream` (`BECore/File/FileStream.h`): the `SDL_IOStream` under `File`, for code that hands a stream to SDL. Adapt: nothing.
- `build-project.md`, "Windows check": the checklist of a check on Windows. Adapt: nothing.

## Changed
- On Windows a file open for writing can be read by others, as on the other platforms, and `FileMode::CreateNew` is race-free there. Adapt: nothing.
- On Windows the log goes to stderr too, beside the debugger's output. Adapt: nothing.
- The engine compiles and passes its tests under `cl` and under ASan on Windows; under ASan every engine block has one alignment (64). Adapt: nothing.
- A new table of a panel asset has measured columns in its first frame. Adapt: nothing.
