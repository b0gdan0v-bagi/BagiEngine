# Foreign fonts and Ogg files reach readers that do not check bounds

- Version: 1.86.1
- Entry: untrusted-font-ogg
- Date: 2026-12-27
- Bump: patch

## Changed
- A font is checked before it is parsed (`CheckFontData`, `BECore/Text/FontCheck.h`): a damaged or hostile file is refused with an error, and the fallback font draws, instead of a crash. A damaged kerning or name table only switches that table off.
- An `.ogg` clip decoded whole has the length limit of a FLAC clip, 10 minutes at 48 kHz (`kMaxDecodedClipFrames`; the FLAC-named constant is deprecated), and its decoder a bounded memory. Streamed music is not affected.
- The sides of a PNG, JPEG or BMP are checked before the decoder allocates: a picture over 16384 on a side and a JPEG without its end are refused. `ReadImageFile` tells the format by the content and reads these three only.
