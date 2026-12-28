# Generate, the todo panel, chats and the console lose no work

- Version: 1.92.6
- Entry: bugs-win2
- Date: 2026-12-28
- Bump: patch

## Added
- `LoadArtGenProvenance()`: reads a generation record and says why it cannot.
- `artgen_poll` takes `instance`, `run` and `setup`: which service asks, and what it holds.

## Changed
- The todo panel: an answer of the store that is no success no longer loses an entry; an entry goes to the store it was written for; editing keeps the entry, its context and the selection. Entries that were already waiting need one click of Send now.
- Two editors keep each other's chats and export choice. Closing or restarting a chat, and quitting with several, no longer freezes the window.
- The Console follows a log with lines of several rows, and opens a file also in an editor started from Explorer. Lines lost by a full log are told.
- The Profiler panel can write a trace after Stop. A program in the background no longer shows a false spike.
- A packaged editor started by a relative name restarts with its project. `BagiMigrate` takes folders with non-ASCII names on Windows.
- Quitting on Android no longer waits for a telemetry post on a dead link.
- Generate: a long prompt, negative or title is kept whole; New, Duplicate and Save as replace no other preset without a second click; names of a set that differ only in letter case are refused; an unreadable generation record stops Accept; Keep refuses a file that a later accept replaced; the panel says what Accept would replace; a run whose service is gone ends as failed, and Cancel works without a service; a large reference picture no longer stops the editor for each order.
- `ArtGenPresetForm::title`, `prompt` and `negative` are `String`; `kTitleSize`, `kPromptSize`, `kNegativeSize` and `ReadArtGenProvenance()` are deprecated. Adapt: call `LoadArtGenProvenance()` and handle the error.
- An agent cannot run `todo.discard`: throwing an entry away is the person's. `todo.sendNow` stays open to it.
