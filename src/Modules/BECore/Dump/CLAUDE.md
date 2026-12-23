# State dump

A dump is a file of one moment of a running app, for a person or an agent to return to it. It is not a save (`Save/CLAUDE.md`): a save is the app's own schema and outlives versions, a dump holds engine internals and dies with the build.

## Files

| File | Holds |
|------|-------|
| `StateDump.h` | `StateDump` (app, unsaved rows, `body` with one element per part), `StateDumpError` and its kinds, the format version, the caps, the extension |
| `StateDumpFile.{h,cpp}` | the writer and the reader: the envelope, the only code that knows the file |

Tests: `tests/BECore/StateDumpFileTest.cpp`.

## The file

XML, so that a person and an agent can read it: `<stateDump version app engineVersion contentVersion>`, then `<unsaved>` with a `<row what why>` for each thing the dump does not hold, then the parts of the state. Both directions take only a name ending in `.state.xml`, so no dump is written over another file of the machine.

## One build reads it

The reader takes a dump of the same format, engine version (exact), content version and app, and answers `VersionMismatch` for any other. The state is component fields as the classes are today: nothing migrates it.

## What a reader trusts

Nothing: the file may be edited or damaged. The size is checked before the file is read and the nesting before anything recurses over it; the envelope is exact (no unknown element or attribute, none twice); a refusal returns no part of the dump. A new part is added to the reader's list, and its own reader checks what is inside before the live app is touched.
