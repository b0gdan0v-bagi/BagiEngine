# The engine's readers and name checks share one set of text helpers

- Version: 1.103.0
- Entry: use-shared-helpers-core
- Date: 2026-12-29
- Bump: minor

## Changed
- `content_validate` takes a `null` `project`, `cook` or `document` as left out.
- `doc_open` with `create` refuses a Windows device name (`con`, `aux`, `com1` and the like): pick another name.
- The name of a new app may not hold a C1 control character.
- Names and values quoted in the errors of the readers and of a method call are cut between characters, and C1 control characters in them are masked.
- `BECore::Migrate::kByteOrderMark` is deprecated: use `Utf8::WithoutByteOrderMark`.
