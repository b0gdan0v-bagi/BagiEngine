# Telemetry

The app's channel to its makers: `Telemetry` (`Telemetry.h`) takes typed records and blocks of bytes (`Attach`) and keeps them as sealed pieces. An app opts in with `Open(TelemetryOptions)`; nothing is recorded before that, nor while the consent is not `Granted`, which the player gives on the engine's own screen ("Consent screen"). `Update(now)` drives the transport of `SetTransport`; which one the application gives it: "Transports". What a receiver of the pieces implements: `RECEIVER.md`.

**Thread:** main thread only.

## How an app uses it

`CoreManager::GetTelemetry()` is the channel the engine drives. The app only opens it, in its first `IApp::Start` (`Open` closes an open channel first); the player's answer comes through the consent screen, or the app passes it to `SetConsent`:

```cpp
CoreManager::GetTelemetry().Open({.directory = saveFolder, .app = "Name", .appVersion = version});
```

`saveFolder` is the folder the app gives `SaveGameService`: in the page `PersistentSaveDirectory()`, elsewhere the app's own (that call returns an empty path there).

| When | What the engine does |
|------|----------------------|
| `Application::Start` | `SetSuppressed` for `--headless`, `--replay` and the manual clock, `SetHost` ("Feedback") and `SetTransport`, before the app |
| End of a frame | `RecordLoaded` with the first one (window, language, seconds since `Application::Start`), then `AddFrame` |
| End of a frame, and between frames of an idle loop | `Update`, then `FrameDemand::WakeAt` of the next due time; while nothing waits, no frame is asked for |
| `AppLifecycle::EnterBackground` | `EnterBackground()`, after the handlers of `EnterBackgroundEvent`: the summary, then what is recorded is stored and a post is started |
| `AppLifecycle::EnterForeground` | `EnterForeground()`: the time away ends |
| In a page, the tab is hidden / shown | `EnterBackground()` / `EnterForeground()` (`src/Modules/SDL/CLAUDE.md`, "Posting data") |
| `Application::Cleanup` | `Close()`, after the apps have shut down, then the transport goes |

## The session records

An open and granted channel records these without any app code (`TelemetryEvents.h`):

| Record | When | `data` |
|--------|------|--------|
| `TelemetrySessionStarted` | once a run, at the end of the first frame, or at the `Open` or grant that comes later | `platform`, `windowWidth`, `windowHeight` (window units), `pixelDensity`, `displayScale`, `language` |
| `TelemetrySessionLoaded` | with the record above | `seconds` from `Application::Start` to the end of the first frame |
| `TelemetrySessionSummary` | at every move to the background and at `Close()`, once a frame has been counted | `foregroundSeconds` since the first `Open`, `frames`, `p50Ms` / `p95Ms` / `p99Ms` of the frames' `cpuMs`, `worst` (the longest frames: `t`, `cpuMs` and the stage times of `FrameStats`), `language` |

A summary covers the whole run up to it, so a receiver takes the latest one of a stream: a phone may end a process in the background without a word. Held frames are not counted. Percentiles come from the fixed buckets of `TelemetryFrameTimes`. The frames are counted in memory while the channel is open, whatever the consent; a record leaves them only when the consent is `Granted`.

## What a record may hold

A record is a `BE_EVENT`; its reflected fields become `data`. It leaves the device, so it holds no name, address, token, file path or text a person typed. The only identity is the install id, a random number made at the first grant. Two records carry more: `TelemetryCrash` the log lines and the stack of a failed run, `TelemetryFeedback` the text the player typed and the log lines, with the state and the picture beside it, which show what the app shows. So **an app logs nothing personal, and its state (`IControllableApp::WriteState`) holds nothing personal**.

## The log tail and the scrubber

While the channel records, with a folder or without one and in a page too, it holds a `TelemetryLogTail`: the last lines the frame flush delivered (`kTelemetryLogLines`, each cut to `kTelemetryLogLineBytes`). A deny or `Close()` forgets them, so nothing logged without consent is kept. The lines are the process's, since the crash handler reads them in a signal handler, so a second channel of one process gets none.

Every text that may leave the device passes `ScrubTelemetryText`: the home folder becomes `~`, also where the cut of a line ends the text inside the folder's own name, and the value of a `token=`, in any case of letters, becomes `***`. A new text of a record goes through it too.

## Feedback

A feedback is what a player reports from inside the app, taken in two steps so that it shows what the player saw before a form covered it: `DraftFeedback()` (the log tail, the state, the active scene, the language; the caller adds the pixels), then `SendFeedback(draft, text)`. Nothing is taken unless `CanTakeFeedback()`, and `SendFeedback` answers false too when the folder cannot take the record, and then neither it nor its files are sent: the form keeps the text.

The files go first, each an attachment: `screenshot.png` (longer side `kTelemetryScreenshotSide`, else `kTelemetrySmallScreenshotSide`, else left out) and `state.json` (left out when over the limit or not whole JSON). Then the record, in a piece of its own sealed at once:

| Record | `data` |
|--------|--------|
| `TelemetryFeedback` | `text` (scrubbed, cut to `kMaxTelemetryFeedbackTextBytes`), `scene`, `language`, `log` (the oldest lines give way until the record fits a piece), `attachments`: `name`, `index`, `bytes` of each file |

The state and the picture come from an `ITelemetryHost` (`SetHost`): the engine's (`src/Application/TelemetryHost.cpp`) gives `WriteState` of the active controllable app and the engine's PNG encoder. The scrubber replaces text only: nothing is removed from a picture.

## The form

`TelemetryFeedbackComponent` and `assets/ui/feedback.ui.xml` are the engine's screen over the two steps. An app puts this node on a top layer and, wherever it likes, a button with the action `FeedbackOpen`:

```xml
<node name="Feedback" layer="90"><components>
  <component type="TelemetryFeedbackComponent"/>
  <component type="UICanvasComponent" source="assets/ui/feedback.ui.xml" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" modal="true" visible="false"/>
</components></node>
```

| Action | What the form does |
|--------|--------------------|
| `FeedbackOpen` | takes the draft and shows itself once the picture of the screen without it has arrived (with none when the renderer cannot take one). While `CanTakeFeedback()` is false a consent component of the scene asks first ("Consent screen"); without one, or with nothing to ask, a warning and no form |
| `FeedbackSend`, also Enter in the field | `SendFeedback`, then says saved or failed; saved clears the field, a blank text does nothing |
| `FeedbackCancel` | closes and drops the draft |

A disabled component and a left scene close it too. The engine ships no words: the app's table holds `feedback.title`, `feedback.hint`, `feedback.note` (it tells the player that a screenshot, log lines and the game's state go with the text), `feedback.send`, `feedback.cancel`, `feedback.saved` and `feedback.failed`. A screen file of the app's own keeps the field bound to the variable `feedback.text` and the elements `FeedbackSaved` and `FeedbackFailed`. A build with asserts also opens the form by Ctrl+Shift+B and by four fingers down at once.

## Consent screen

`TelemetryConsentComponent` and `assets/ui/consent.ui.xml` are the engine's screen over `SetConsent` and `RequestDeletion`, on a node like the form's, in every scene that has to ask:

```xml
<node name="Consent" layer="95"><components>
  <component type="TelemetryConsentComponent"/>
  <component type="UICanvasComponent" source="assets/ui/consent.ui.xml" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" modal="true" visible="false"/>
</components></node>
```

It asks by itself while the channel is open, not suppressed and the consent is `NotAsked`. With a closed or suppressed channel it shows nothing.

| Action | What it does |
|--------|--------------|
| `TelemetryAllow`, `TelemetryDecline` | the question's two answers |
| `TelemetryPrivacy` | shows the settings: the text, the switch, "delete my data", "close" |
| `TelemetryPrivacyClose` | closes them |
| `TelemetryConsentSet` with the value `on` or `off` | grants or denies |
| `TelemetryDeleteData` | `RequestDeletion()`, and the screen says that the request will be sent |

**An app's own settings screen** needs no code: the component keeps the UI variable `telemetry.consent` (`on` / `off`), so a row with `UIToggleComponent bind="telemetry.consent" action="TelemetryConsentSet" onValue="on" offValue="off"` is the switch, and a button emits `TelemetryDeleteData`.

**Feedback without consent:** `FeedbackOpen` shows the question, also after a "no"; "allow" grants and then opens the form, whose picture does not hold the question.

The words are the app's: `consent.title`, `consent.text`, `consent.allow`, `consent.decline`, `consent.send`, `consent.delete`, `consent.deleted`, `consent.close`. `consent.text` is what the player agrees to, so a change of what is collected changes it. A screen file of the app's own keeps the element names of `TelemetryConsentNames` that the component shows and hides.

## The piece format

A piece has an address, `(stream, index)`, and a kind (`TelemetryPieceKind`): event lines, an attachment, or a deletion request. An event piece is UTF-8 JSON lines, every line ending in `\n`. The number `kTelemetryFormatVersion` names this format.

| Line | Content |
|------|---------|
| 0 | `{"event":"start","version":1,...}` with `stream` (32 lower-case hex, one per run), `index`, `install` (32 hex), `app`, `appVersion`, `engine`, `platform` (`SDL_GetPlatform()`), `started` (Unix seconds of the session) and `dropped` (the events and attachments this run had lost when the piece began) |
| 1.. | `{"event":"<type name>","t":<seconds since the session began>,"data":{...}}` |

An attachment (`Telemetry::Attach`) is the raw bytes alone, with no start line: a record of an event piece names it by its index, within the same stream, so a receiver learns the run and the build from that record. The two arrive apart and either can be lost, so **a receiver accepts a record whose attachment never comes, and an attachment no record names**.

A deletion request (`Forget`) is one line, `{"install":"<32 hex>"}`, with an index of the stream of the run that posts it.

A receiver must accept gaps in `index`: a piece pushed out by the limits, refused or dropped by a deny is never sent.

## Sending

`ITelemetryTransport` posts one piece at a time, a waiting deletion request ahead of the rest, then oldest first, and is polled; a piece stays until its answer is final. A post under way when its piece is dropped (a deny, a deletion request) cannot be taken back: nothing else starts until it ends, and its answer is ignored. `EnterBackground()` starts a post too, since a hidden page or a phone may get no further `Update`.

| Answer | From HTTP (`TelemetryPostResultForHttp`) | The piece |
|--------|------------------------------------------|-----------|
| `Sent` | 2xx | removed |
| `Retry` | 3xx, 401, 403, 404, 429, 5xx, no answer | stays; the next post waits, the delay doubles up to its bound |
| `Refused` | any other | removed and counted as dropped; a deletion request waits as with `Retry` |

3xx, 401, 403 and 404 are no refusal of the data: a sign-in can redirect or run out, a key be changed, a receiver not be deployed yet. The limits and the retention bound what waits.

A retry posts the same bytes, and an answer can be lost after the receiver stored the piece. So **a receiver treats the same `(stream, index)` with the same bytes as success**, and other bytes under a stored address as a refusal.

## Transports

`MakeTelemetryTransport(url, key)` (`src/Application/TelemetryTransport.h`) picks one from what the build was configured with (`cmake/CLAUDE.md`, "The telemetry receiver"): no address, no transport, and the pieces wait. A transport posts `<url>/<stream>/<index>` as `RECEIVER.md` says.

| Platform | How it posts | Needs |
|----------|--------------|-------|
| Page | `WebPostStartBytes` to its own origin, with the page's credentials (`PageTelemetryTransport`) | an address that is a path, `/...` |
| Desktop | `HttpClient` on a thread of its own (`ThreadedTelemetryTransport`) | a key, and `https://` with a TLS backend (macOS, Windows; `http://` only to the loopback) |
| Android | `HttpsURLConnection` of `BagiActivity` over JNI, on the same thread; a post given up is disconnected (`cancelTelemetry`), and one that lasts past the total limit is disconnected by a watchdog | a key and `https://` |

A post that does not end in a status is `Retry`. Giving one up (a newer `Start()`, the end of the run) sends the piece again later, the same bytes. The key is in the build, the request header and no log line.

## Consent, install id and the folder

`TelemetryOptions::directory` is the app's save folder; the channel keeps `telemetry/` below it (`TelemetrySpool`) and no other file there survives an `Open`. Without a directory everything stays in memory. These are plain files, not save slots, so `SaveGameService::List()` does not show them; every write and removal is followed by `NotifySaveChanged()`, for the page.

| File | Content |
|------|---------|
| `state.json` | `TelemetryState`: consent, install id and the ids still to be deleted. Damaged, oversized or with a field it does not know, it reads as `NotAsked` |
| `<started>-<stream>-<index>.jsonl` | one sealed piece, written at the seal and removed once its answer is final, the cap pushes it out or the consent is withdrawn |
| `<started>-<stream>-<index>.bin` | one attachment, kept and removed as a piece; only its size is checked at `Open` |
| `<started>-<stream>-<number>.crash` | a crash report ("Crash reports"): number 0 is the crash, the others failed assertions; removed once its record is stored or the consent is withdrawn |

- **Order:** the names sort by the run's start, then the index, which is the order of sending; a run sends what earlier runs left.
- **Exactly once:** a run can end after the receiver stored a piece and before the file went; the next run posts the same bytes under the same address.
- **Consent:** `SetConsent(Denied)` drops what is recorded and deletes the stored pieces, but keeps the install id: a later request to delete on the receiver needs it.
- **A state that cannot be written** is written again: by `Update` with a back-off, at once by `EnterBackground` and `Close`. Meanwhile a `state.json` that says `Granted` against a later answer is removed, so the next run reads `NotAsked`.
- **Deletion:** `RequestDeletion()` (while `CanRequestDeletion()`) sets `Denied` and moves the install id to the list of the state, so that the request outlives the run; a later grant makes a new id. The request is the one thing posted without consent, and only `Sent` takes its id off the list, which holds `kMaxTelemetryDeletions` and then forgets the oldest. A suppressed run posts nothing.
- **Retention:** `Open` removes the pieces, attachments and crash reports of runs that began more than `kTelemetryRetentionDays` ago, the time a receiver keeps them.
- **`Close()`** stores the open piece and does not wait for the transport.
- **`SetSuppressed(true)`** (before `Open`) is a run that must not count: nothing is read, recorded or written.
- Pieces are written with no disk sync (a seal is on the main thread); one that a power loss damaged fails the check of its lines and is removed. The state is synced.

## Crash reports

While a channel is open, granted, not suppressed and has a folder, it holds a `TelemetryCrashHandler`; a deny, `Close()` and the channel's destructor remove it. The hooks are the process's, so a second channel of one process gets none.

| System | Hooked | The stack |
|--------|--------|-----------|
| macOS, iOS, Linux | `sigaction` for SEGV, ABRT, BUS, ILL, FPE and TRAP, then the previous action | `backtrace` with symbol names |
| Android | the same | none |
| Windows | `SetUnhandledExceptionFilter`, which then calls the previous filter; an `abort()` raises no exception | bare addresses |
| Web | the page's script, below | of the JavaScript error, or of the call of `abort`, where the browser gives one |

A report is text: `kind` and `reason` lines, what was prepared at install (`engine`, `app`, `appVersion`, `contentVersion`, `platform`, `image` as the load address and the build identifier, by which a stack is read later), `stack:` with its lines, `log:` with the lines of the log tail.

**In the handler** only async-signal-safe calls, on buffers and paths prepared at install (`TelemetryCrashText`, `Detail::CrashFile`): no allocation, no lock, no `printf`, no engine service. The alternate signal stack is the installing thread's, so a stack overflow of another thread leaves no report.

**Failed assertions:** the same handler reports a failed `ASSERT` or `FATALERROR` (not an `EXPECT`) from any thread, so only a build that compiles them in has these reports. One report a site and at most `TelemetryAssertSites::kMaxSites` a run, whatever the consent did in between. It runs before `DebugBreakHandler`, so where that traps, the run leaves the assertion's report and the trap's. A page has no such handler: there the trap alone is reported, as `kind: error` with the browser's trap message as the reason, and the site is only in the console lines.

**In a page** a crashed module writes nothing, so the script `bagi-web-crash` of `web/shell.html` does (`TelemetryPageCrash.h` is the C++ side). While it is armed it keeps a report of an uncaught error, an unhandled rejection or an abort in `localStorage`, bounded in number and size, with `image` as the build's commits and `log` as the console's lines (those since the arming). The channel arms it while the consent is granted and it has a folder, disarms it (which forgets the reports) on any other consent, and mutes it when suppressed; `Close()` leaves it armed. The arming outlives the load, so a failure before the next `Open` is kept too, with no `stream` or build lines. A report is removed once its piece is in the folder, which the page writes to IndexedDB a moment later.

**Pickup:** the next `Open` that finds the consent granted turns each report, of the folder and of the page, into a `TelemetryCrash` record (`kind`: `signal`, `exception`, `assert` or `fatal`, and from a page `error`, `rejection` or `abort`; `reason`; `stream` and `started` of the failed run; its build and `image`; `stack`; `log`) in a piece of its own, and removes the report once that piece is on the disk; a piece that cannot be written is not sent from memory either, and the report stays for a later run. A record too long for a piece loses its oldest log lines, then its deepest frames. Grouping and filing them: `tools/telemetry/CLAUDE.md`, "Crash groups".

## Limits

`TelemetryLimits` holds them. A piece is sealed when the next line does not fit; a line that does not fit an empty piece is dropped and counted. Over the total of the event pieces the oldest that is not being posted goes and its events are counted. Attachments have a limit each and a total of their own: an empty or larger one is refused, over the total the oldest goes, and each counts as one. A piece is also sealed by `Update` once its flush interval has passed. `Send` with warm buffers allocates nothing; sealing allocates.
