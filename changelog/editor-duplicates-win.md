# Duplicated code of the editor panels is one code each

- Version: 1.104.1
- Entry: editor-duplicates-win
- Date: 2026-12-29
- Bump: patch

## Changed
- The String Table and the Theme Editor keep unsaved edits when the file on disk changes into one that cannot be read, and say why; before, the panel could empty.
- The Todo store's address no longer takes an IPv6 literal, as "My GPU machine" already did not: the HTTP client cannot connect to one, and the store looked offline.
- History lines and worker labels of the Todo tab show control characters as blanks.
- `AsciiText` has `IsBlank`, `IsWhitespace` and `TrimEnd`.
