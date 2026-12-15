# The Todo tab

The editor's way to the todo store: file an entry and read the entries without an agent. Editor code only: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`.claude/rules/widgets-module.md`), so a build without the editor has neither it nor its tests. It holds what has no window (types, JSON, the sign-in, the session and its transports, the rules) and the two tab models. The HTTP client the transport uses is `RemoteControl/CLAUDE.md`, "The HTTP client".

| File | Purpose |
|------|---------|
| `TodoStoreTypes.h` | `TodoEntry`, `TodoArea`, `TodoTag`, `TodoEvent`, `TodoLink`, `TodoNewEntry` and the caps (`kMaxTodo*`) |
| `TodoStoreJson.h/.cpp` | `ParseTodoEntries`, `ParseTodoEntry`, `ParseTodoAreas`, `ParseTodoTags`, `ParseTodoEvents`, `ParseTodoRefusal`, `WriteTodoNewEntry`, `ParseTodoNewEntry` (its inverse) |
| `TodoLogin.h/.cpp` | `TodoLogin`, `TodoSecret`, `CheckTodoAddress`, `ReadTodoLogin` / `WriteTodoLogin`, `ImportTodoCliLogin` |
| `TodoTransport.h/.cpp` | `ITodoTransport`, `TodoRequest`, `TodoReply`, `MakeDesktopTodoTransport()` |
| `HttpTodoTransport.h/.cpp` | the desktop transport over `HttpClient`, only with `BE_WITH_REMOTE_CONTROL` |
| `NullTodoTransport.h/.cpp` | the transport of a build with no sockets: every request answers Offline |
| `TodoSession.h/.cpp` | `TodoSession`, the editor's one view of the store: state, areas, tags, entries, one request in flight |
| `TodoOutbox.h/.cpp` | `TodoOutbox` (the entries not in the store yet, with their states), `ReadTodoOutbox` / `WriteTodoOutbox` (`todo-outbox.json`) |
| `TodoForm.h/.cpp` | the new-entry form's rules, no window: `MakeTodoEntryId`, `SplitTodoTagText`, `ClassifyTodoTags`, `ChooseDefaultArea`, `CheckTodoNewEntry` |
| `TodoContext.h/.cpp` | `BuildTodoContext` (the `context` of a new entry from what the editor knows), `FormatTodoLogTail` |
| `TodoPanelModel.h/.cpp` | `TodoPanelModel`, the `IPanelModel` of the "New entry" tab, and its reflected view `TodoPanelView` |
| `TodoEntryFilter.h/.cpp` | the Entries tab's rules, no window: `FilterTodoEntries`, `TodoStatusChoices`, `CollectTodoTags`, `IsTodoEntryMine`, `FormatTodoEntryFacts`, `MakeTodoDashboardUrl` |
| `TodoChangeSignal.h/.cpp` | `ResolveTodoChangedPath`, `TodoChangeSignal` (the signal file's modification time) |
| `TodoSelectionWatch.h/.cpp` | `TodoSelectionWatch`: the selected node's path and asset, read once per move |
| `TodoEntriesModel.h/.cpp` | `TodoEntriesModel`, the `IPanelModel` of the "Entries" tab, and its reflected view `TodoEntriesView` |
| `TodoText.h` | the text helpers of the folder: `CutTodoText` (a cut at a UTF-8 boundary), `WithoutTodoBom`, `TrimTodoText`, `LowerTodoAscii`, `UpperTodoAscii`, `ContainsTodoString`, `PercentEncodeTodoText` (a path segment or a query value) |

## The store's answers

The service is a remote program of its own and may change: every reader tolerates what it does not know and bounds what it keeps. The shapes are what `todo.py --json list --body`, `area list`, `history <id>` and `show <id> --json` print.

- **No DOM:** a `JsonTape` over the answer, the checked helpers of `Control/ControlParams.h` (`.claude/rules/json-tape.md`), a byte order mark skipped first, the first of two equal keys read.
- **A key this build does not know is ignored; a missing optional key, `null` and a wrong type of an optional key are the default** (empty, 0, false). A row needs a non-empty string `id` and a string `title` (an event: a `kind`; an area: an `id`; a tag: a `name`); otherwise it is dropped, and a list that dropped rows or hit its cap writes one `LOG_WARNING` with the count (`TodoRows::dropped`, `capped`). An answer that is no JSON or no list is an error sentence, which the session turns into `Offline` or `Refused` (never into an empty list).
- **Caps** (`TodoStoreTypes.h`, `kMaxTodo*`) bound the rows of a list, the tags and links of an entry and every text; a text is cut at a character boundary.
- **`context`** is kept as compact JSON text with sorted keys (`WriteJsonSorted`), so it is compared and posted without a tree; one past `kMaxTodoTextBytes` is left out (a JSON text cannot be cut), and one that is no object is none.
- **A history line** (`TodoEvent`) has the time up to the seconds, the actor, the kind and a text made of the scalars of its `data` (`key=value`, one level of objects as `object.key=value`).
- **A refusal** (`ParseTodoRefusal`) is the `detail` of an error body (a string, or the `msg` of each validation item), cut, control characters as blanks; with none it is empty and the caller names the HTTP status. A proxy's HTML page is never shown.
- **`WriteTodoNewEntry`** is the body `todo.py add` sends: sorted keys, never `null`, `context` embedded as an object. The store refuses `tags` it does not know, so a new one goes in `newTags`.
- **Tests:** `TodoStoreJsonTest`, on synthetic fixtures.

## The form's rules

`TodoForm` is what the "New entry" form decides, pure and tested alone. An id is a slug of the title (`MakeTodoEntryId`: ASCII letters and digits only, so a Cyrillic title gives `entry`; a taken id gets `-2`, `-3`, ...). `ClassifyTodoTags` sends the tags the store has to `tags` (in its spelling) and the rest to `newTags`. `CheckTodoNewEntry` never quotes the person's text. `ChooseDefaultArea` is the area named like the active game, else `engine`, else the first that is not stopped.

## The context

`BuildTodoContext(TodoContextInput)` is the `context` object of a new entry, from what the editor knows: `node` (the primary selected node's path), `asset`, `scene`, `game`, `branch` and `commit` (the engine's checkout: `ReadGitBranch`, `ReadGitCommit` from `EngineRepositoryStart()`, files only), `screenshot` and `log`. The keys are the ones `todo.py add --context-file` names; an empty text is left out. The input is plain strings, so the builder reads no engine service.

- **What never goes:** the token, the picture (only the **path** of the last viewport capture) and anything the person did not see: the form's preview shows exactly this text.
- **Bounds:** a text is cut to `kMaxTodoContextTextBytes`, `log` keeps its last `kMaxTodoContextLogLines` lines, control characters are blanks, and the whole stays within `kMaxTodoTextBytes` (the log loses its oldest line first).
- **`FormatTodoLogTail`** takes the last records of a `LogHistory` that are not `Debug`. The log can hold a path or a name the person typed: it goes to the store only because the person sees it in the preview and may switch the context off.
- **Tests:** `TodoContextTest`, `GitBranchTest`.

## The outbox

What the person filed and the store has not taken is the outbox (`TodoOutbox`, pure state: no network, no clock, no file), so an offline store, a closed editor or a refusal loses nothing. An item is `Waiting`, `Sending` or `Refused` (never retried by itself; the person retries, edits (`TakeForEdit`) or discards it). One id is queued once, at most `kMaxTodoOutbox` items; the caller sends the oldest `Waiting` one, and only **while the tab is open**. `GetVersion()` moves on every change, which is when the caller writes the file.

- **The file** `todo-outbox.json` (`.claude/rules/widgets-module.md`, "Per-user files"): `{"entries": [<the body of WriteTodoNewEntry, plus `refusal`>], "version": 1}`, written with `WritePrivateFile`, so the old file stays when a write fails. It holds the person's text and the log tail: private like `todo-login.json` (a file others can read is refused by name: the caller must not write the outbox after that error) and **never in a log line or a sentence** (counts, ids and file names only). `Sending` is not written, so after a crash the item is `Waiting` again and the store, which refuses a used id, has the last word.
- **Nothing is dropped silently:** a file that does not parse, is over `kMaxTodoOutboxFileBytes`, holds no list or has a newer `version` is moved to `todo-outbox.json.bad` (`.bad.2`, ...; an earlier copy is never overwritten) and the outbox starts empty; rows that are no entry, repeat an id or pass the limit are left out and the file is copied the same way. `TodoOutboxLoad::notice` says so. A copy or move that fails is an error and the file stays.
- **The file is always one the editor reads back:** `Add()` refuses an entry when the waiting ones would fill more than half of `kMaxTodoOutboxFileBytes`, and `WriteTodoOutbox` refuses a text over the limit. Tests: `TodoOutboxTest`.

## The sign-in

`todo-login.json` in the editor's user folder (`EditorUserDirectory()`; `.claude/rules/widgets-module.md`, "Per-user files") holds `url`, `token` and `name`: the person's own token, the keys of the file `todo.py login` saves. Deleting the file signs out.

- **Private like `mcp-token`:** written with `WritePrivateFile`; a file `IsPrivateFile` says others can read is refused with a sentence that names the file. Unlike `mcp-token` it is not made anew, so the person fixes the mode or signs in again. An error never quotes the text.
- **The token never reaches a log or a message:** it lives in `TodoSecret`, which formats as `<token>`; `Reveal()` is for the code that builds the request. It is checked to be visible ASCII, so it cannot carry a line break into a header.
- **`CheckTodoAddress`** is the `service_address` rule of `tools/todo/bagitodo_cli.py`: `https://host[:port]`, or `http://` to `localhost` / `127.0.0.1` only, no path, query, fragment or user name (`https://a@b` would name another host than it shows). A token goes only to an address that passes, on read, on write and in `HttpClient::Send`.
- **Import:** `ImportTodoCliLogin` reads the file of `todo.py login` (`$TODO_LOGIN_FILE`, else `$XDG_CONFIG_HOME/bagitodo/login.json`, else `~/.config/bagitodo/login.json`; `ResolveTodoCliLoginPath` is pure over a lookup); the caller stores it with `WriteTodoLogin`, on the person's command. It never reads a checkout's `.env`: that token is the checkout's and limited to its areas, not the person's. Unknown keys of `todo-login.json` are kept and written back.
- **Tests:** `TodoLoginTest`.

## The session and the transports

`TodoSession` (a `Singleton`, main thread only) is what the panel reads and outlives it. It owns an `ITodoTransport` (the desktop's one is made on the first request) and the sign-in, and its state is `NoSignIn`, `Idle`, `Loading`, `Ready`, `Offline` or `Refused` with a sentence in `GetStatusText()`.

- **Who calls what:** `SetUserDirectory` and `ReloadSignIn` (after the file changed), `Refresh()` when the tab opens or the person asks, `Update()` once per frame, `GetVersion()` to know when to rebuild what is drawn, `SubmitNewEntry()` and then `TakeSubmitResult()`. Nothing is sent without a sign-in; the transport does the waiting.
- **One request in flight.** `RequestEvents()` meanwhile returns false and `SubmitNewEntry()` returns an error that says why (the caller keeps what it has and asks again). Every request has a tag; `ReloadSignIn()`, `SetTransport()` and `Drop` cancel the one in flight and forget its tag, so its late reply is dropped. A submit dropped so ends as `Offline`, never silently. A `Refresh()` that arrives while a poll or a history read is in flight is remembered and runs when its reply is taken, so the refresh after a `Done` submit is not lost; during a refresh or a submit it does nothing. The three calls above clear the memory.
- **`Poll()`** asks the entries alone with the last `ETag` and never sets `Loading`, so the state line does not flicker; a 304 moves no version. Before the first load it is a `Refresh()`; a failure ends as a refresh's does.
- **`RequestEvents(id)`** reads `/api/v1/entries/<id>/events` (the id percent-encoded as a path segment) into `GetEvents()` (oldest first), with its own `TodoEventsState` (`None`, `Loading`, `Ready`, `Failed` with `GetEventsText()`, the store's `detail` or the failure, never a body) and `GetEventsVersion()`; it never changes `GetState()` or the rows, since a history that does not load is not an offline store.
- **A refresh** asks `/api/v1/areas`, then `/api/v1/tags` (`GetTags()`: the tags a new entry may name), then `/api/v1/entries` for the statuses but `closed` with the last `ETag`: a 200 replaces the rows and moves the version, a 304 changes nothing (the areas and the tags move it only when they differ); a refused or unreadable answer ends the refresh. `Offline` is a connect, TLS, timeout or protocol failure, an answer that does not parse (the old rows stay) and a 5xx; `Refused` is a 4xx with the store's `detail`. The next `Refresh()` recovers from either.
- **A new entry** is one `POST`: 200 or 201 is `Done`, any 4xx is `Refused` with the `detail` (an unknown tag, an id taken), the rest `Offline`. The session does not refresh after it.
- **`HttpTodoTransport`** has one thread (started with the first request), one request at a time, and calls `WakeMainLoop()` after the reply is in place. Its destructor sets the cancel flag and joins. The request, token included, lives only inside the worker's call; the address check is `HttpClient::Send`'s second guard behind `CheckTodoAddress`.
- **`NullTodoTransport`** is for a build with no `RemoteControl`: the tab says "no sockets in this build". The web editor (`editor-todo-web`) sets its own `ITodoTransport` over `fetch` with `SetTransport`.
- **Tests:** `TodoSessionTest` over `TodoFakeTransport` (a scripted store that checks the token is only in the token) and `HttpTodoTransportTest` against a loopback server.

## The tab's model

`TodoPanelModel` (`IPanelModel`) is what `TodoPanel.xml` binds to through `TodoPanelView`: the form fields the controls write, and what the model writes (the lists, `contextPreview`, `formError`, `stateText`/`stateStyle`, the bools of each block, `pending` rows). It reads the form again in each `Update` and never caches a bound field.

- **Every entry goes through the outbox.** `todo.send` checks the form, makes the id (taken: the session's entries, the outbox, and the ids the person took back with `todo.edit`, which the store may hold), splits the tags against `GetTags()`, builds the context when attached, queues it with `inbox = true`, writes `todo-outbox.json`, and only then clears the form. A queue or a write that fails keeps the form and says why; a file that could not be read is never written over. `todo.edit` takes only a refused entry, and only into an empty form.
- **When it sends.** In `Update`, so only while the panel is open: the oldest `Waiting` entry, when the session is signed in and idle. After a try that found the store offline the next waits `kTodoRetrySeconds`; `todo.sendNow` and `todo.refresh` skip the wait, a refusal is never retried by itself. `Done` removes the entry, rewrites the file and refreshes the session, `Offline` makes it `Waiting`, `Refused` keeps the text and the store's sentence.
- **What makes the preview move** (nothing else rebuilds it): `SceneNodeSelectedEvent` and `SceneSelectionChangedEvent` (each only sets a flag: their pointers are valid for the event), `AssetSelectedEvent`, the active game and scene, the log history's version, the serial of `GetLastViewportCapture()`, the attach switch.
- **The default area** is chosen when the areas are known and until the person chooses one; a choice the store no longer lists is dropped. With no area ever read and a sign-in present, the one area offered is the active game's name, else `engine`, so an offline tab can still queue an entry (a wrong guess is a refusal the person edits). The model reloads the sign-in only while no request is in flight; the state line reads `Signed in as <name> at <address>` (never the token).
- **Tests:** `TodoPanelModelTest`.

## The panel asset

`config/panels/TodoPanel.xml` (id `Todo`, `view.todo`, hidden at start, `titleBind` the model's `windowTitle`) is a `PanelTabs` over two sources, `todo` (`TodoPanelModel`) and `entries` (`TodoEntriesModel`, listed second: the model that sends a waiting entry wins the frame's one request slot). Tab "New entry": the state line (a `PanelText` per `stateStyle`, since a style is not bindable) with the sign-in button while `showSignIn`, the form, the "Context" preview and Send, then the pending table whose buttons take the row's `id`. Tab "Entries" repeats the state line (ids prefixed `e`, bound to `todo.*`, so the line and the refresh button are the form's), then the controls, the list and the card of the next section. A condition reads a bool, not whether a text is empty, hence the `has*` fields. `areaHints` (why an area is stopped) is not drawn: a `PanelCombo` over a list of scalars has no per-row tooltip. The panel is in `kNotInBrowser` (`view.todo`, `todo.`, which covers the entries commands), in `GetPhonePanelTable` (hidden) and in `GetWorkspacePanels`, and the View menu names it.
- **Tests:** `TodoPanelAssetTest` loads the shipped asset under the real predicates and reads every binding, condition and row field of both tabs from live models.

## The Entries tab

`TodoEntriesModel` is the list, the filters and the card of one entry over what `TodoSession` holds (`GetEntries()` carries bodies, dependencies, tags and `context`, so a card needs no request). **It writes nothing to the store:** the editor cannot tell what the token's permissions allow (the store filters the list by area and a refusal is the state line's sentence), so there is no action button. `closed` entries are not loaded (the refresh leaves them out). The model answers only `todo.entries.select` (an unknown id does nothing), `.clearFilters` and `.openDashboard`, and only while open; the refresh button is `todo.refresh` of the form's model.

- **Filters** (`FilterTodoEntries`, pure, the store's order kept): *Mine* is `filedBy` equal to the sign-in's name; status (`TodoStatusChoices`; Inbox is the `inbox` flag); area; tag (the tags of the loaded entries); *About here*: `context.node` equals the primary selected node's path or `context.asset` the Asset Browser's selected asset (`TodoSelectionWatch`; the model clears the box while neither is known, since a disabled ticked box would hide every row); a search over id, title, summary, status note, tags and body, **ASCII case-insensitive only** (a Cyrillic title is found by its exact case), not over the context.
- **Rebuilds:** the rows are made again only when a key moved (the session's version, state and sign-in name, a filter, the selection watch's version, the selected row); a settled frame calls nothing and allocates nothing (`GetRowRebuilds()` is the test's counter). A selected entry the filters hide keeps its card; one gone from the session's list clears it and says so in `goneText`.
- **The history** (`RequestEvents`, newest first in the card) is asked when a row is selected and again when the entry's `version` moved; a `Failed` read is asked again only then or when the person selects the row again, so a store that refuses does not get a request per frame. A reply for an earlier selection is not shown.
- **The poll:** only while `OnOpenChanged(true)` was told and the session is `Ready` or `Offline` with nothing in flight, the model calls `Poll()` every `kTodoPollSeconds` after the last answer, or at once when the signal file changed, never oftener than `kTodoMinPollGapSeconds`. The signal file is `TODO_CHANGED_FILE` or `~/.claude/todo/changed.json` (`ResolveTodoChangedPath`; `tools/todo/CLAUDE.md`, "Settings"): `TodoChangeSignal` looks at its modification time once per `kTodoSignalCheckSeconds` (a steady look allocates nothing; the first look only records). The signal tells of changes made on this machine; only the poll shows one made in the web dashboard. The clock, the signal path and the URL opener are seams a test sets.
- **Open dashboard** opens `<address>/app/roadmap?area=<area>` (`MakeTodoDashboardUrl`, empty for an address `CheckTodoAddress` refuses) with `SDL_OpenURL`; the store has no page for one entry here. A failed open is the `notice`.
- **Tests:** `TodoEntryFilterTest`, `TodoChangeSignalTest`, `TodoEntriesModelTest`.
