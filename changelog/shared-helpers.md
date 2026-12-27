# Shared helpers: text, paths, environment, hex, parameters, rectangles

- Version: 1.86.0
- Entry: shared-helpers
- Date: 2026-12-27
- Bump: minor

## Added
- Text: `Utf8::WithoutByteOrderMark`, `Encode`, `HasControlCharacter`, `QuotableText`; `PercentEncode` (`BECore/Text/UrlText.h`); `AsciiText::IsControl`, `IsNameCharacter`, `IsIdentifier`; `StringUtils` joins names with a separator.
- Files and paths: `IsRegularFile`, `IsReachedByLink`, `PathIsConfined`, `PathIsDeviceName`, `HomeFolder` and `ExpandHome` (`BECore/File/HomeFolder.h`), `FileSystem::FindInTopLayer`.
- `ReadEnvironmentVariable` (`BECore/Utils/Environment.h`): a variable that is set and not empty, as UTF-8 on Windows too.
- `HexText.h` (random and fixed-length hex), `WideText.h` (UTF-8 to UTF-16 for Windows calls), `ByteStream.h` (little-endian words and a bounds-checked cursor), `Backoff` (`BECore/Time/Backoff.h`), and the shared registration token and named registry.
- Control methods: `ReadOptionalParam`, `ReadParamInt`, `FindGivenParam`, `RefuseInvalidParams`; `ReadParamCount` moved to `BECore/Control/ControlParams.h`; `JsonHasMembers`, `JsonCompactText`.
- Math: `Rect::Contains`, `ContainsClosed`, `Corners`, `Intersection`; `Vec3::IsFinite`, `Vec4::IsFinite`; `AlignUp`; `PositiveOrZero` and `LoopedClipTime` (`BECore/Animation/ClipTime.h`).
