# The Todo tab

The editor's way to the todo store: file an entry and read the entries without an agent. Editor code only: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`.claude/rules/widgets-module.md`), so a build without the editor has neither it nor its tests. This folder holds what has no window (types, JSON, the sign-in, the session and its transports) and the tab's model, which goes over the session. The HTTP client the transport uses is `RemoteControl/CLAUDE.md`, "The HTTP client".

| File | Purpose |
|------|---------|
| `TodoStoreTypes.h` | `TodoEntry`, `TodoArea`, `TodoTag`, `TodoEvent`, `TodoLink`, `TodoNewEntry` and the caps (`kMaxTodo*`) |
| `TodoStoreJson.h/.cpp` | `ParseTodoEntries`, `ParseTodoEntry`, `ParseTodoAreas`, `ParseTodoTags`, `ParseTodoEvents`, `ParseTodoRefusal`, `WriteTodoNewEntry`, `ParseTodoNewEntry` (its inverse) |
| `TodoLogin.h/.cpp` | `TodoLogin`, `TodoSecret`, `CheckTodoAddress`, `ReadTodoLogin` / `WriteTodoLogin`, `ImportTodoCliLogin` |
| `TodoTransport.h/.cpp` | `ITodoTransport`, `TodoRequest`, `TodoReply`, `MakeDesktopTodoTransport()` |
| `HttpTodoTransport.h/.cpp` | the desktop transport over `HttpClient`, only with `BE_WITH_REMOTE_CONTROL` |
| `NullTodoTransport.h/.cpp` | the transport of a build with no sockets: every request answers Offline |
| `TodoSession.h/.cpp` | `TodoSession`, the editor's one view of the store: state, areas, entries, one request in flight |
| `TodoOutbox.h/.cpp` | `TodoOutbox` (the entries not in the store yet, with their states), `ReadTodoOutbox` / `WriteTodoOutbox` (`todo-outbox.json`) |
| `TodoForm.h/.cpp` | the new-entry form's rules, no window: `MakeTodoEntryId`, `SplitTodoTagText`, `ClassifyTodoTags`, `ChooseDefaultArea`, `CheckTodoNewEntry` |
| `TodoContext.h/.cpp` | `BuildTodoContext` (the `context` of a new entry from what the editor knows), `FormatTodoLogTail` |
| `TodoPanelModel.h/.cpp` | `TodoPanelModel`, the `IPanelModel` of the tab, and its reflected view `TodoPanelView` |
| `TodoText.h` | `CutTodoText` (a cut at a UTF-8 boundary), `WithoutTodoBom` |

## The store's answers

The service is a remote program of its own and may change: every reader tolerates what it does not know and bounds what it keeps. The shapes are what `todo.py --json list --body`, `area list`, `history <id>` and `show <id> --json` print (the CLI shows the service's JSON as it is); the public reference is `tools/todo/bagitodo_cli.py` and the CLI the loader caches.

- **No DOM:** a `JsonTape` over the answer, the checked helpers of `Control/ControlParams.h` (`.claude/rules/json-tape.md`), a byte order mark skipped first, the first of two equal keys read. The text is never kept by the tape: the rows own `String`s.
- **A key this build does not know is ignored; a missing optional key, `null` and a wrong type of an optional key are the default** (empty, 0, false). A row needs a non-empty string `id` and a string `title` (an event: a string `kind`; an area: an `id`; a tag: a `name`, with `entries` and `live` counts); otherwise it is dropped, and a list that dropped rows, or hit its cap, writes one `LOG_WARNING` with the count. `TodoRows::dropped` and `capped` carry the same for the caller. An answer that is no JSON or no list is an error sentence, which the session turns into the state `Offline` or `Refused` (never into an empty list).
- **Caps** (`TodoStoreTypes.h`): the rows of a list, the tags and links of an entry, a body or summary (`kMaxTodoTextBytes`), a label (`kMaxTodoLabelBytes`). A text is cut at a character boundary, so the cut never breaks UTF-8 that the tape already validated.
- **`context`** is kept as compact JSON text with sorted keys (`WriteJsonSorted`), the form the entry is written in, so it is compared and posted without a tree; one past `kMaxTodoTextBytes` is left out (a JSON text cannot be cut), and a `context` that is no object is none.
- **A history line** (`TodoEvent`) has the time up to the seconds, the actor, the kind and a text made of the scalars of its `data` (`key=value`, the objects directly in `data` one level deep as `object.key=value`); what the store adds to `data` later shows up there without a change here.
- **A refusal** (`ParseTodoRefusal`) is the `detail` of an error body: a string, or the `msg` of each item of a validation list. It is cut, control characters become blanks, and an answer with none is empty, so the caller names the HTTP status instead. A proxy's HTML page is never shown.
- **`WriteTodoNewEntry`** is the body `todo.py add` sends: sorted keys, `area`, `body` (may be empty), `id` and `title` always; `context`, `inbox`, `newTags`, `priority`, `status` and `tags` only when set. Never `null`; the `context` text is embedded as an object, or left out when it is not one. The store refuses `tags` it does not know, which is why a new one goes in `newTags`.
- **Tests:** `TodoStoreJsonTest`, on synthetic fixtures made from the shapes above (no real titles or tokens).

## The form's rules

`TodoForm` is what the tab's "New entry" form decides, pure and tested alone. An id is a slug of the title (`MakeTodoEntryId`: ASCII letters and digits only, so a Cyrillic title gives `entry`; a taken id gets `-2`, `-3`, ...; `isTaken` is asked for the ids the session and the outbox hold). A typed tag list is split lower-cased (`SplitTodoTagText`) and `ClassifyTodoTags` sends the tags the store has to `tags` (in the store's spelling) and the rest to `newTags`, because the store refuses `tags` it does not know. `CheckTodoNewEntry` returns a sentence for the person and never quotes their text. `ChooseDefaultArea` is the area named like the active game, else `engine`, else the first that is not stopped.

## The context

`BuildTodoContext(TodoContextInput)` is the `context` object of a new entry, from what the editor knows: `node` (the primary selected node's path), `asset`, `scene`, `game`, `branch` and `commit` (the engine's checkout: `ReadGitBranch`, `ReadGitCommit` from `EngineRepositoryStart()`, files only), `screenshot` and `log`. The keys are the ones `todo.py add --context-file` names; the text is compact with sorted keys, like a stored `context`. An empty text is left out. The input is plain strings, so the builder reads no engine service and the panel's model fills it.

- **What never goes:** the token (no input carries it), the picture (only the **path** of the last viewport capture, a local file the store cannot open), and anything the person did not see: the form's preview shows exactly this text.
- **Bounds:** a text is cut to `kMaxTodoContextTextBytes` at a character boundary, `log` keeps its last `kMaxTodoContextLogLines` lines of at most `kMaxTodoEventTextBytes`, a control character is a blank, and the whole stays within `kMaxTodoTextBytes`: when it does not, the log loses its oldest line first.
- **`FormatTodoLogTail`** takes the last records of a `LogHistory` that are not `Debug` as `<time> <LEVEL> <category>: <message>`. The log can hold a path or a name the person typed: it goes to the store only because the person sees it in the preview and may switch the context off.
- **Tests:** `TodoContextTest`; `GitBranchTest` for `ReadGitCommit` (loose and packed refs, a detached HEAD, a worktree's `commondir`, a ref that leaves `refs/`).

## The outbox

What the person filed and the store has not taken is the outbox (`TodoOutbox`, pure state: no network, no clock, no file), so an offline store, a closed editor or a refusal loses nothing. An item is `Waiting`, `Sending` (the request is on its way) or `Refused` (the store said no: never retried by itself, the person retries, edits or discards it; `TakeForEdit` gives a refused entry back to the form). One id is queued once, at most `kMaxTodoOutbox` items; the caller sends the oldest `Waiting` one, and only **while the tab is open**: a closed tab sends nothing. `GetVersion()` moves on every change, which is when the caller writes the file.

- **The file** `todo-outbox.json` (`.claude/rules/widgets-module.md`, "Per-user files"): `{"entries": [<the body of WriteTodoNewEntry, plus `refusal` for a refused one>], "version": 1}`, sorted keys, indent 2, written with `WritePrivateFile`, so the old file stays when a write fails. It holds the person's text and the log tail: private like `todo-login.json` (a file others can read is refused by name and not replaced: after that error the caller must not write the outbox) and **never in a log line or a sentence** (counts, ids and file names only). `Sending` is not written, so after a crash the item is `Waiting` again and the store, which refuses a used id, has the last word. Unknown keys of the file are kept (`Extra()`).
- **Nothing is dropped silently:** a file that does not parse, is over `kMaxTodoOutboxFileBytes`, holds no list or has a newer `version` is moved to `todo-outbox.json.bad` (`.bad.2`, ... when one is there; an earlier copy is never overwritten) and the outbox starts empty; rows that are no entry, repeat an id or pass the limit are left out of the outbox and the whole file is copied the same way. The sentence of `TodoOutboxLoad::notice` says so. A copy or move that fails is an error and the file stays.
- **The file is always one the editor reads back:** `Add()` refuses an entry when the waiting ones would fill more than half of `kMaxTodoOutboxFileBytes` (a context of 64 KiB and a text of 64 KiB make a big row), and `WriteTodoOutbox` refuses a text over the limit.
- **Tests:** `TodoOutboxTest`, in a `TestTempFolder`.

## The sign-in

`todo-login.json` in the editor's user folder (`EditorUserDirectory()`; `.claude/rules/widgets-module.md`, "Per-user files") holds `url`, `token` and `name`: the person's own token, the keys of the file `todo.py login` saves. Deleting the file signs out.

- **Private like `mcp-token`:** written with `WritePrivateFile`, and a file `IsPrivateFile` says others can read is refused with a sentence that names the file. Unlike `mcp-token` it is not made anew (a sign-in cannot be), so the person fixes the mode or signs in again. Every error names the file and never quotes the text.
- **The token never reaches a log or a message:** it lives in `TodoSecret`, which formats as `<token>` (`TodoLogin` formats as a whole with the same rule); `Reveal()` is for the code that builds the request. The token is also checked to be visible ASCII, so it cannot carry a line break into a header.
- **`CheckTodoAddress`** is the `service_address` rule of `tools/todo/bagitodo_cli.py`: `https://host[:port]`, or `http://` to `localhost` / `127.0.0.1` only, no path, query, fragment or user name (`https://a@b` would name another host than it shows). A token goes only to an address that passes, on read, on write and in `HttpClient::Send`.
- **Import:** `ImportTodoCliLogin` reads the file of `todo.py login` (`$TODO_LOGIN_FILE`, else `$XDG_CONFIG_HOME/bagitodo/login.json`, else `~/.config/bagitodo/login.json`; `ResolveTodoCliLoginPath` is pure over a lookup) and returns it; the caller stores it with `WriteTodoLogin`, on the person's command. It never reads a checkout's `.env`: that token is the checkout's and limited to its areas, not the person's. Unknown keys of `todo-login.json` are kept and written back; the file is written with indent 2 and sorted keys.
- **Tests:** `TodoLoginTest`, in a `TestTempFolder` (never the real folders; the mode check is POSIX only and skipped on Windows).

## The session and the transports

`TodoSession` (a `Singleton`) is what the panel reads; it outlives the panel, its model and a mode switch. Main thread only. It owns an `ITodoTransport` (the desktop's one is made on the first request) and the sign-in, and its state is `NoSignIn`, `Idle`, `Loading`, `Ready`, `Offline` or `Refused` with a sentence in `GetStatusText()`.

- **Who calls what:** `SetUserDirectory` and `ReloadSignIn` (after the file changed), `Refresh()` when the tab opens or the person asks, `Update()` once per frame, `GetVersion()` to know when to rebuild what is drawn, `SubmitNewEntry()` and then `TakeSubmitResult()`. Nothing is sent without a sign-in; the tab's first frames are not blocked by anything, since the transport does the waiting.
- **One request in flight.** A `Refresh()` meanwhile does nothing, `SubmitNewEntry()` returns the reason (the caller keeps the entry and tries again). Every request has a tag; `ReloadSignIn()` and `SetTransport()` cancel the one in flight and forget its tag, so its late reply is dropped. A submit dropped so ends as `Offline`, never silently.
- **A refresh** asks `/api/v1/areas`, then `/api/v1/tags` (`GetTags()`: the tags a new entry may name; a refused or unreadable answer ends the refresh like the entries' does), then `/api/v1/entries` for the statuses but `closed` with the last `ETag`: a 200 replaces the rows and moves the version, a 304 changes nothing (the areas and the tags move the version only when they differ). `Offline` is a connect, TLS, timeout or protocol failure, an answer that does not parse (the old rows stay, one warning) and a 5xx; `Refused` is a 4xx (401 and 403 included) with the store's `detail`. The next `Refresh()` recovers from either.
- **A new entry** is one `POST`: 200 or 201 is `Done` (the store's id when it sent one), any 4xx is `Refused` with the `detail` (a tag the store does not know, an id taken), the rest `Offline`. The session does not refresh after it.
- **`HttpTodoTransport`** has one thread (started with the first request), one request at a time, `HttpClient::Send` with its settings, and calls `WakeMainLoop()` after the reply is in place. Its destructor sets the cancel flag and joins, so quitting waits at most for a name lookup. The request, token included, lives only inside the worker's call. The transport adds `Accept`, `Content-Type` and `If-None-Match`; the address check (`http` to loopback only) is `HttpClient::Send`'s second guard behind `CheckTodoAddress`.
- **`NullTodoTransport`** is for a build with no `RemoteControl`: the tab says "no sockets in this build". The web editor is `editor-todo-web`: it makes its own `ITodoTransport` over the page's `fetch` and sets it with `SetTransport`.
- **Tests:** `TodoSessionTest` over `TodoFakeTransport` (a scripted store that checks the token is in the request's token and nowhere else) and `HttpTodoTransportTest` against a loopback server.

## The tab's model

`TodoPanelModel` (`BE_CLASS`, `IPanelModel`) is what `TodoPanel.xml` binds to through `TodoPanelView`: the form fields the controls write (`title`, `body`, `tagsText`, `area`, `attachContext`), and what the model writes (`areaItems` with the stopped areas last and marked in `areaHints`, `tagHint`, `contextPreview`, `formError`, `stateText`/`stateStyle`, `notice`, `windowTitle`, the bools of each block, `pending` rows). It reads the form again in each `Update` and never caches a bound field.

- **Every entry goes through the outbox.** `todo.send` checks the form (`CheckTodoNewEntry`), makes the id (taken: the session's entries, the outbox, and the ids the person took back with `todo.edit`, which the store may hold), splits the tags against `GetTags()`, builds the context when attached, queues it with `inbox = true`, writes `todo-outbox.json`, and only then clears the form. A queue or a write that fails keeps the form and says why; a file that could not be read (`_outboxUsable` false) is never written over. `todo.edit` takes only a refused entry, and only into an empty form, so no typed text is lost.
- **When it sends.** In `Update`, so only while the panel is open: the oldest `Waiting` entry, when the session is signed in and idle. After a try that found the store offline (the session's state, or the last submit) the next waits `kTodoRetrySeconds`; `todo.sendNow` and `todo.refresh` skip the wait, a refusal is never retried by itself. `Done` removes the entry, rewrites the file and refreshes the session (the new id is taken), `Offline` makes it `Waiting`, `Refused` keeps the text and the store's sentence. The clock is a function pointer a test replaces.
- **What makes the preview move** (and nothing else rebuilds it, so a settled frame allocates nothing): `SceneNodeSelectedEvent` and `SceneSelectionChangedEvent` (each only sets a flag: their pointers are valid for the event; `ISceneEditorHost::ReadSelection()` copies, so it is read once per move and not while the context is not attached), `AssetSelectedEvent`, the active game and scene, the log history's version, the serial of `GetLastViewportCapture()`, the attach switch. The preview shows the text `BuildTodoContext` makes, one `key: value` line each.
- **The default area** is chosen when the areas are known and until the person chooses one; a choice the store no longer lists is dropped.
- **Tests:** `TodoPanelModelTest` over `TodoFakeTransport` and `ProbeSceneEditorHost`.

## The panel asset

`config/panels/TodoPanel.xml` (id `Todo`, `view.todo`, hidden at start, `titleBind` the model's `windowTitle`) is a `PanelTabs` with one tab, "New entry": the state line (a `PanelText` per `stateStyle`, since a style is not bindable) with the sign-in button while `showSignIn`, the form, the "Context" preview and Send, then the pending table whose buttons take the row's `id`. Stage 3 and 4 add their tabs to the same bar. The asset reads `hasFormError` and `hasTagHint` because a condition reads a bool, not whether a text is empty; the model sets both at the end of `Update`. `areaHints` is not drawn: a `PanelCombo` over a list of scalars has no per-row tooltip. The panel is in `kNotInBrowser` (`view.todo`, `todo.`), in `GetPhonePanelTable` (hidden on a phone) and in `GetWorkspacePanels`, and the View menu names it.
- **Tests:** `TodoPanelAssetTest` loads the shipped asset under the real predicates and reads every binding, condition and row field of it from a live model.
