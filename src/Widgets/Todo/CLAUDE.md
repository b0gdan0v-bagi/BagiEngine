# The Todo tab

The editor's way to the todo store: file an entry and read the entries without an agent. Editor code only: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`.claude/rules/widgets-module.md`), so a build without the editor has neither it nor its tests. It holds what has no window (types, JSON, the sign-in, the session, the rules) and the three tab models. The HTTP client: `RemoteControl/CLAUDE.md`, "The HTTP client".

| File | Purpose |
|------|---------|
| `TodoStoreTypes.h` | `TodoEntry`, `TodoArea`, `TodoTag`, `TodoEvent`, `TodoLink`, `TodoNewEntry` and the caps (`kMaxTodo*`) |
| `TodoStoreJson.h/.cpp` | the `ParseTodo*` readers of the store's answers, `WriteTodoNewEntry` and its inverse `ParseTodoNewEntry` |
| `TodoLogin.h/.cpp` | `TodoLogin`, `TodoSecret`, `CheckTodoAddress`, `ReadTodoLogin` / `WriteTodoLogin`, `ImportTodoCliLogin` |
| `TodoTransport.h/.cpp` | `ITodoTransport`, `TodoRequest`, `TodoReply`, `MakeDesktopTodoTransport()` |
| `HttpTodoTransport.h/.cpp` | the desktop transport over `HttpClient`, only with `BE_WITH_REMOTE_CONTROL` |
| `NullTodoTransport.h/.cpp` | the transport of a build with no sockets: every request answers Offline |
| `TodoSession.h/.cpp` | `TodoSession`, the editor's one view of the store: state, areas, tags, entries, one request in flight |
| `TodoOutbox.h/.cpp` | `TodoOutbox` (the entries not in the store yet, with their states), `ReadTodoOutbox` / `WriteTodoOutbox` (`todo-outbox.json`) |
| `TodoForm.h/.cpp` | the new-entry form's rules, no window |
| `TodoContext.h/.cpp` | `BuildTodoContext`, `FormatTodoLogTail` |
| `TodoPanelModel.h/.cpp` | `TodoPanelModel`, the `IPanelModel` of the "New entry" tab, and its reflected view `TodoPanelView` |
| `TodoEntryFilter.h/.cpp` | the Entries tab's rules, no window: `FilterTodoEntries`, `MakeTodoDashboardUrl` and the choices and texts of the card |
| `TodoChangeSignal.h/.cpp` | `ResolveTodoChangedPath` / `ResolveTodoChangedFile`, `TodoSteadySeconds`, `TodoChangeSignal` (the signal file's modification time) |
| `TodoSelectionWatch.h/.cpp` | `TodoSelectionWatch`: the selected node and asset |
| `TodoEntriesModel.h/.cpp` | `TodoEntriesModel`, the `IPanelModel` of the "Entries" tab, and its reflected view `TodoEntriesView` |
| `TodoWorkersJson.h/.cpp` | `ParseTodoWorkers` (the answer of `worker.py list --json`), `FormatTodoTokens` |
| `TodoWorkersSource.h/.cpp` | `ITodoWorkersSource`, the child process behind it, the pure launch and root rules |
| `TodoWorkersModel.h/.cpp` | `TodoWorkersModel`, the `IPanelModel` of the "Workers" tab, and its reflected view `TodoWorkersView` |
| `TodoText.h` | the text helpers of the folder: `CutTodoText` (at a UTF-8 boundary), `WithoutTodoBom`, `TrimTodoText`, ASCII case helpers, `PercentEncodeTodoText` |

## The store's answers

The service is a remote program of its own and may change: every reader tolerates what it does not know and bounds what it keeps. The shapes are what `todo.py --json list --body`, `area list`, `history <id>` and `show <id> --json` print; `ParseTodoWorkers` follows the same rules.

- **No DOM:** a `JsonTape` and the checked helpers of `Control/ControlParams.h` (`.claude/rules/json-tape.md`), a byte order mark skipped, the first of two equal keys read.
- **A key this build does not know is ignored; a missing optional key, `null` and a wrong type of an optional key are the default** (empty, 0, false). A row needs a non-empty string `id` and a string `title` (an event: a `kind`; an area: an `id`; a tag: a `name`); otherwise it is dropped, and a list that dropped rows or hit its cap writes one `LOG_WARNING` with the count. An answer that is no JSON or no list is an error sentence, which the session turns into `Offline` or `Refused` (never into an empty list).
- **Caps** (`TodoStoreTypes.h`, `kMaxTodo*`) bound the rows of a list, the tags and links of an entry and every text; a text is cut at a character boundary.
- **`context`** is kept as compact JSON text with sorted keys (`WriteJsonSorted`); one past `kMaxTodoTextBytes` is left out (a JSON text cannot be cut), and one that is no object is none.
- **A refusal** (`ParseTodoRefusal`) is the `detail` of an error body (a string, or the `msg` of each validation item), cut, control characters as blanks; with none it is empty and the caller names the HTTP status.
- **`WriteTodoNewEntry`** is the body `todo.py add` sends: sorted keys, never `null`, `context` as an object; a tag the store lacks goes in `newTags`.

## The form's rules

`TodoForm` is what the "New entry" form decides, pure and tested alone. An id is a slug of the title (`MakeTodoEntryId`: ASCII letters and digits only, so a Cyrillic title gives `entry`; a taken id gets `-2`, ...). `ClassifyTodoTags` sends the tags the store has to `tags` and the rest to `newTags`. `CheckTodoNewEntry` never quotes the person's text. `ChooseDefaultArea`: the area named like the active game, else `engine`, else the first not stopped.

## The context

`BuildTodoContext(TodoContextInput)` is the `context` object of a new entry: `node`, `asset`, `scene`, `game`, `branch` and `commit` (the engine's checkout: `ReadGitBranch`, `ReadGitCommit` from `EngineRepositoryStart()`), `screenshot` and `log`, the keys `todo.py add --context-file` names; an empty text is left out. The input is plain strings: the builder reads no engine service.

- **What never goes:** the token, the picture (only the **path** of the last viewport capture) and anything the preview does not show.
- **Bounds:** a text is cut to `kMaxTodoContextTextBytes`, `log` keeps its last `kMaxTodoContextLogLines` lines, control characters are blanks, the whole stays within `kMaxTodoTextBytes` (the log loses its oldest line first).
- **`FormatTodoLogTail`** takes the last records of a `LogHistory` that are not `Debug`; it goes to the store only because the preview shows it and the person may switch the context off.
- **Tests:** `TodoContextTest`, `GitBranchTest`.

## The outbox

What the person filed and the store has not taken is the outbox (`TodoOutbox`, pure state: no network, clock or file), so an offline store, a closed editor or a refusal loses nothing. An item is `Waiting`, `Sending` or `Refused` (never retried by itself; the person retries, edits or discards it). One id is queued once, at most `kMaxTodoOutbox` items; the caller sends the oldest `Waiting` one, **while the tab is open**, and writes the file when `GetVersion()` moves.

- **The file** `todo-outbox.json` (`.claude/rules/widgets-module.md`, "Per-user files"): `{"entries": [<the body of WriteTodoNewEntry, plus `refusal`>], "version": 1}`, written with `WritePrivateFile` (the old file stays when a write fails). It holds the person's text: private like `todo-login.json` (one others can read is refused by name and not written over) and **never in a log line or a sentence**. `Sending` is not written: after a crash the item is `Waiting` again and the store, which refuses a used id, has the last word.
- **Nothing is dropped silently:** a file that does not parse, is over `kMaxTodoOutboxFileBytes`, holds no list or has a newer `version` is moved to `todo-outbox.json.bad` (`.bad.2`, ...; never over an earlier copy) and the outbox starts empty; rows that are no entry, repeat an id or pass the limit are left out and the file is copied the same way; `TodoOutboxLoad::notice` says so. A copy or move that fails is an error and the file stays.
- **The file is always one the editor reads back:** `Add()` refuses an entry when the waiting ones would fill over half of `kMaxTodoOutboxFileBytes`, and `WriteTodoOutbox` refuses a text over it. Tests: `TodoOutboxTest`.

## The sign-in

`todo-login.json` in the editor's user folder (`EditorUserDirectory()`; `.claude/rules/widgets-module.md`, "Per-user files") holds `url`, `token` and `name`: the person's own token, the keys of the file `todo.py login` saves. Deleting the file signs out.

- **Private like `mcp-token`:** written with `WritePrivateFile`; a file `IsPrivateFile` says others can read is refused with a sentence that names it (not made anew: the person fixes the mode or signs in again). An error never quotes the text.
- **The token never reaches a log or a message:** it lives in `TodoSecret`, which formats as `<token>`; `Reveal()` is for the code that builds the request. It is checked to be visible ASCII (no line break into a header).
- **`CheckTodoAddress`** is the `service_address` rule of `tools/todo/bagitodo_cli.py`: `https://host[:port]`, or `http://` to `localhost` / `127.0.0.1` only, no path, query, fragment or user name. A token goes only to an address that passes, on read, on write and in `HttpClient::Send`.
- **Import:** `ImportTodoCliLogin` reads the file of `todo.py login` (`$TODO_LOGIN_FILE`, else `$XDG_CONFIG_HOME/bagitodo/login.json`, else `~/.config/bagitodo/login.json`; `ResolveTodoCliLoginPath` is pure over a lookup); the caller stores it with `WriteTodoLogin` on the person's command. It never reads a checkout's `.env`: that token is the checkout's, limited to its areas. Unknown keys of `todo-login.json` are kept.
- **Tests:** `TodoLoginTest`.

## The session and the transports

`TodoSession` (a `Singleton`, main thread only) outlives the panel. It owns an `ITodoTransport` (the desktop's is made on the first request) and the sign-in; its state is `NoSignIn`, `Idle`, `Loading`, `Ready`, `Offline` or `Refused` with a sentence in `GetStatusText()`.

- **Callers:** `ReloadSignIn` after the sign-in file changed, `Refresh()` when the tab opens or on the button, `Update()` per frame, `GetVersion()` to know when to rebuild, `SubmitNewEntry()` then `TakeSubmitResult()`. Nothing is sent without a sign-in.
- **One request in flight.** Meanwhile `RequestEvents()` returns false and `SubmitNewEntry()` returns an error that says why. Every request has a tag; `ReloadSignIn()`, `SetTransport()` and `Drop` cancel the one in flight, so its late reply is dropped (a submit dropped so ends as `Offline`, never silently). A `Refresh()` during a poll or a history read is remembered and runs when that reply is taken; during a refresh or a submit it does nothing.
- **`Poll()`** asks the entries alone with the last `ETag` and never sets `Loading` (no flicker); a 304 moves no version. Before the first load it is a `Refresh()`.
- **`RequestEvents(id)`** reads `/api/v1/entries/<id>/events` into `GetEvents()` (oldest first) with its own `TodoEventsState` (`None`, `Loading`, `Ready`, `Failed` with `GetEventsText()`, never a body) and `GetEventsVersion()`; it never changes `GetState()` or the rows: a history that does not load is not an offline store.
- **A refresh** asks `/api/v1/areas`, `/api/v1/tags` (`GetTags()`: the tags a new entry may name), then `/api/v1/entries` for the statuses but `closed` with the last `ETag`: a 200 replaces the rows and moves the version, a 304 changes nothing (the areas and tags move it only when they differ); a refused or unreadable answer ends the refresh. `Offline` is a connect, TLS, timeout or protocol failure, an answer that does not parse (the old rows stay) and a 5xx; `Refused` a 4xx with the store's `detail`. The next `Refresh()` recovers from either.
- **A new entry** is one `POST`: 200 or 201 is `Done`, a 4xx `Refused` with the `detail`, the rest `Offline`; no refresh follows by itself.
- **`HttpTodoTransport`** has one thread (started with the first request), one request at a time, and calls `WakeMainLoop()` after the reply is in place; its destructor sets the cancel flag and joins. The token lives only inside the worker's call.
- **`NullTodoTransport`** is for a build with no `RemoteControl` ("no sockets in this build"); the web editor (`editor-todo-web`) sets its own `ITodoTransport` over `fetch`.
- **Tests:** `TodoSessionTest` over `TodoFakeTransport` (checks the token is only in the token) and `HttpTodoTransportTest` against a loopback server.

## The tab's model

`TodoPanelModel` is what `TodoPanel.xml` binds to through `TodoPanelView`: the form fields the controls write, and what the model writes (the lists, `contextPreview`, `formError`, `stateText`/`stateStyle`, the bools of each block, `pending` rows). It reads the form again in each `Update` and never caches a bound field.

- **Every entry goes through the outbox.** `todo.send` checks the form, makes the id (taken: the session's entries, the outbox, and the ids taken back with `todo.edit`, which the store may hold), splits the tags against `GetTags()`, builds the context when attached, queues it with `inbox = true`, writes `todo-outbox.json`, and only then clears the form. A queue or a write that fails keeps the form and says why; a file that could not be read is never written over. `todo.edit` takes only a refused entry, into an empty form.
- **When it sends.** In `Update`, only while the panel is open: the oldest `Waiting` entry, when the session is signed in and idle. After an offline try the next waits `kTodoRetrySeconds`; `todo.sendNow` and `todo.refresh` skip the wait. `Done` removes the entry, rewrites the file and refreshes the session, `Offline` makes it `Waiting`, `Refused` keeps the text and the store's sentence.
- **The preview moves only on** the scene selection events (each sets a flag: their pointers are valid for the event), `AssetSelectedEvent`, the active game and scene, the log history's version, the serial of `GetLastViewportCapture()` and the attach switch.
- **The default area** is chosen when the areas are known, until the person chooses one; a choice the store no longer lists is dropped. With no area ever read and a sign-in present, the one area offered is the active game's name, else `engine`, so an offline tab can still queue an entry. The sign-in is reloaded only while no request is in flight; the state line reads `Signed in as <name> at <address>` (never the token).

## The panel asset

`config/panels/TodoPanel.xml` (id `Todo`, `view.todo`, hidden at start, `titleBind` the model's `windowTitle`) is a `PanelTabs` over three sources, `todo` (`TodoPanelModel`), `entries` (`TodoEntriesModel`, listed second: the model that sends a waiting entry wins the frame's one request slot) and `workers` (last: it asks the store for nothing). Tab "New entry": the state line (a `PanelText` per `stateStyle`, since a style is not bindable) with the sign-in button while `showSignIn`, the form, the "Context" preview and Send, then the pending table whose buttons take the row's `id`. Tab "Entries" repeats the state line (ids prefixed `e`, bound to `todo.*`, so the line and the refresh button are the form's), then the controls, the list and the card of "The Entries tab". Tab "Workers" is `visible="workers.available"` and writes `workers.shown` through `selectedBind`. A condition reads a bool, not whether a text is empty, hence the `has*` fields. `areaHints` is not drawn: a `PanelCombo` over scalars has no per-row tooltip. The panel is in `kNotInBrowser` (`view.todo`, `todo.`: every command of the tabs), `GetPhonePanelTable` (hidden) and `GetWorkspacePanels`, and the View menu names it.
- **Tests:** `TodoPanelAssetTest` loads the shipped asset under the real predicates and reads every binding, condition and row field of all tabs from live models.

## The Entries tab

`TodoEntriesModel` is the list, the filters and the card of one entry over what `TodoSession` holds (`GetEntries()` carries the bodies, so a card needs no request). **It writes nothing to the store:** the editor cannot tell what the token's permissions allow, so there is no action button. `closed` entries are not loaded. The model answers only `todo.entries.select` (an unknown id does nothing), `.clearFilters` and `.openDashboard`, and only while open; the refresh button is `todo.refresh` of the form's model.

- **Filters** (`FilterTodoEntries`, pure, the store's order kept): *Mine* is `filedBy` equal to the sign-in's name; status (Inbox is the `inbox` flag); area; tag; *About here*: `context.node` equals the primary selected node's path or `context.asset` the Asset Browser's selected asset (`TodoSelectionWatch`; the model clears the box while neither is known, or a disabled ticked box would hide every row); a search over id, title, summary, status note, tags and body, **ASCII case-insensitive only**, not over the context.
- **Rebuilds:** only when a key moved (the session's version, state and sign-in name, a filter, the selection watch's version, the selected row); a settled frame calls nothing and allocates nothing. A selected entry the filters hide keeps its card; one gone from the session's list clears it and says so in `goneText`.
- **The history** (`RequestEvents`, newest first) is asked when a row is selected and when the entry's `version` moved; a `Failed` read only then or when the row is selected again, so a store that refuses gets no request per frame. A reply for an earlier selection is not shown.
- **The poll:** only while the panel is open and the session is `Ready` or `Offline` with nothing in flight, `Poll()` every `kTodoPollSeconds` after the last answer, or at once when the signal file changed, never oftener than `kTodoMinPollGapSeconds`. The signal file is `TODO_CHANGED_FILE` or `~/.claude/todo/changed.json` (`ResolveTodoChangedPath`; `tools/todo/CLAUDE.md`, "Settings"): `TodoChangeSignal` looks at its modification time once per `kTodoSignalCheckSeconds` (the first look only records). It tells of changes made on this machine; only the poll shows one made in the web dashboard. The clock, the signal path and the URL opener are test seams.
- **Open dashboard** opens `<address>/app/roadmap?area=<area>` (`MakeTodoDashboardUrl`, empty for an address `CheckTodoAddress` refuses) with `SDL_OpenURL`; a failed open is the `notice`.
- **Tests:** `TodoEntryFilterTest`, `TodoChangeSignalTest`, `TodoEntriesModelTest`.

## The Workers tab

`TodoWorkersModel` is a read-only table of `worker.py list --json --store --usage`, the VS Code panel's command (`tools/todo/CLAUDE.md`). Only where `tools/todo/worker.py` lies beside the engine (a checkout, or a game's `engine/`); else `available` is false and the tab is not drawn. **It starts nothing but that one command** (no pause, stop or queue); no cost in money, `list --json` has none.

- **The read** is a `ChildProcess` (`ITodoWorkersSource`; the main thread only polls), at most one at a time, ended after `kTodoWorkersTimeoutSeconds` and cut at `kMaxTodoWorkersAnswerBytes`. The program is `python` on Windows and `python3` elsewhere (`$BAGI_PYTHON` wins), **never `EnginePython()`**: `pythonw` has no standard output. The working directory is the checkout root, or a game's own when the script lies in its `engine/` (`ResolveTodoWorkersRoot`), since the CLI reads that checkout's `.env`: its token is the checkout's, never the editor's sign-in, and without one the answer says `store: off` (rows without titles and progress; the tab says so). The child's output is never logged; a failure's sentence (the exit code, the cut end of standard error) is shown only in the tab.
- **The answer is a remote program's:** `ParseTodoWorkers` follows "The store's answers" (a row needs a `name`; caps `kMaxTodoWorkers`, `kMaxTodoWorkerQueue`). The state word is the CLI's own order: limited, waiting, running, stopped, idle.
- **When it asks** (`Update`, only while the panel is open, the source available and the tab shown): at once on the first show; when the signal file changed (not oftener than `kTodoWorkersMinGapSeconds`); `kTodoWorkersPollSeconds` after the last answer; on `todo.workers.refresh` (skips the gap, never a second child). A tab that is not drawn writes nothing, so the model clears `shown` itself when the panel closes; hiding the tab or closing the panel ends a running child and the next show asks again. A failed read keeps the old rows and sets `errorText`. A settled frame rebuilds and allocates nothing.
- **Tests:** `TodoWorkersJsonTest`, `TodoWorkersSourceTest` (a real `cmake -P` child), `TodoWorkersModelTest` (fakes).
