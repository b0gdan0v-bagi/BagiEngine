# Assert

What runs when an assert fails. The macros, the built-in handlers and their priority order: `.claude/rules/tests-module.md`.

- **CRTDebugHook** (`InstallCRTDebugHooks()`, the first thing `InitializeCoreServices()` does) captures CRT debug reports (heap corruption, invalid parameters) with a stack trace. Windows Debug only, a no-op elsewhere. A Windows Release build says it skipped on stderr; other platforms print nothing, because the browser console shows stderr as an error and the web smoke rejects it.
- **StackTrace** (`CaptureAndPrintStackTrace()`): on Windows it uses DbgHelp, which is single-threaded, so one lock covers its init and every `Sym*` call. That lock is raw: an engine `Mutex` could assert while reporting an assert.
- **`ENGINE_DEBUG_BREAK()`** (`PlatformDebug.h`): on Linux, Android and the web it is a trap that ends the program.
- **LogHandler** flushes a failed `ASSERT` or `FATALERROR` at once on the main thread, so a trap right after loses nothing; an `EXPECT` is a warning and waits for the frame flush.

## Threads and `AssertEvent`

- Any thread may fail an assert. `AssertEvent` wraps `Emit`, `Subscribe`, `Unsubscribe` and `UnsubscribeAll` in one recursive lock of its own, raw for the same reason as above (the channel itself is "one thread only", `Events/CLAUDE.md`). Handlers therefore run on the failing thread one at a time and need no lock for state only they touch. Keep a handler short: every other failing thread waits for it.
- A connection dropped by a `SubscriptionHolder` takes **no** lock. That is safe for a handler that lives to shutdown (the task pool is joined first); a handler removed earlier calls `AssertEvent::UnsubscribeAll(handler)` first, as `IAssertHandler::Disconnect()` does.
- `AssertHandlerManager::Initialize` sorts the handlers by `priority` (stable), disconnects all and reconnects from the highest number to the lowest: a channel calls the last connected first, and the order the config left would otherwise depend on the file.
