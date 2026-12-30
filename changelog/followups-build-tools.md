# An exported desktop app carries the picture codecs, and the script stubs let a call's table leave keys out

- Version: 1.114.2
- Entry: followups-build-tools
- Date: 2026-12-30
- Bump: patch

## Added
- ctest `<Name>ThirdPartyNotices` for a program made with `be_add_headless_executable`, as an app has it.

## Changed
- The export manifest of a desktop app names the shared `webp`, `webpdemux` and `tiff` libraries, which SDL_image loads by name, so an exported app opens such pictures on a machine without them. Adapt: configure and export again.
- The Luau stubs and `script_guide` mark every field of a table that a call takes or gives as optional, and no longer say of its lists that they are read by path. Adapt: write the stubs again (`tools/schema/schema_to_luals.py`).
- An exported project's name may not be a Windows device name with a superscript digit (`COM¹`).
- The web page says when the base of a person's edits is unknown, and leaves the harmless ResizeObserver line out of a report.
- `runlog.py test` judges a build folder of another checkout by the sources of that checkout.
- The Python tools say why an app they started ended, with its threads, and on Windows what they leave out.
