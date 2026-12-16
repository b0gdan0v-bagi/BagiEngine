# The Todo tab

The editor's way to the todo store: file an entry and read the entries without an agent. Editor code only (`BE_EDITOR_WIDGET_FOLDERS`, `.claude/rules/widgets-module.md`): no editor, no folder and no tests. It holds what has no window (types, JSON, the sign-in, the session, the rules) and the three tab models. HTTP client: `RemoteControl/CLAUDE.md`, "The HTTP client".

| File | Purpose |
|------|---------|
| `TodoStoreTypes.h` | `TodoEntry`, `TodoArea`, `TodoTag`, `TodoEvent`, `TodoNewEntry` and the caps (`kMaxTodo*`) |
| `TodoStoreJson.h/.cpp` | the `ParseTodo*` readers of the store's answers, `WriteTodoNewEntry` and `ParseTodoNewEntry` |
| `TodoLogin.h/.cpp` | `TodoLogin`, `TodoSecret`, `CheckTodoAddress`, `ReadTodoLogin` / `WriteTodoLogin`, `ImportTodoCliLogin` |
| `TodoSignIn.h/.cpp` | `TodoSignInFlow` (the device code flow, pure), the parsers of `login/start` and `login/poll`, `ClassifyTodoLoginPage` |
| `TodoOpenUrl.h/.cpp` | `OpenTodoUrl`: the browser, for the sign-in page and the dashboard |
| `TodoTransport.h/.cpp` | `ITodoTransport`, `TodoRequest`, `TodoReply`; `HttpTodoTransport` (with `BE_WITH_REMOTE_CONTROL`) and `NullTodoTransport` (no sockets: Offline) |
| `TodoSession.h/.cpp` | `TodoSession`, the editor's one view of the store |
| `TodoOutbox.h/.cpp` | `TodoOutbox`, `ReadTodoOutbox` / `WriteTodoOutbox` (`todo-outbox.json`) |
| `TodoForm.h/.cpp`, `TodoContext.h/.cpp` | the form's rules; `BuildTodoContext`, `FormatTodoLogTail` |
| `TodoContextSource.h/.cpp`, `TodoContextControl.h/.cpp` | `TodoContextSource`, the one gatherer of the context; the control method `editor_context` |
| `TodoEvents.h` | `TodoNewEntryRequestEvent` (a chat window to the form), `TodoStartAgentRequestEvent` (the card to the chat widget); here because the Terminal folder includes this one |
| `TodoPanelModel.h/.cpp` | `TodoPanelModel` ("New entry") and its view `TodoPanelView` |
| `TodoEntryFilter.h/.cpp`, `TodoEntriesModel.h/.cpp` | the Entries tab's rules and its model `TodoEntriesModel` / `TodoEntriesView` |
| `TodoChangeSignal.h/.cpp`, `TodoSelectionWatch.h/.cpp` | `TodoSteadySeconds`, `TodoChangeSignal`; the selected node and asset |
| `TodoWorkers*.h/.cpp` | `ParseTodoWorkers`, `ITodoWorkersSource` and its child process, `TodoWorkersModel` ("Workers") |
| `TodoText.h` | `CutTodoText` (at a UTF-8 boundary), `WithoutTodoBom`, `TrimTodoText`, `PercentEncodeTodoText` |

## The store's answers

The service is a remote program and may change: every reader tolerates what it does not know and bounds what it keeps. The shapes are what `todo.py --json list --body`, `area list`, `history <id>` and `show <id> --json` print.

- **No DOM:** a `JsonTape` and the checked helpers of `Control/ControlParams.h` (`.claude/rules/json-tape.md`), a byte order mark skipped, the first of two equal keys read.
- **A key this build does not know is ignored; a missing optional key, `null` and a wrong type of an optional key are the default** (empty, 0, false). A row needs a non-empty string `id` and a string `title` (an event: a `kind`; an area: an `id`; a tag: a `name`); otherwise it is dropped, and a list that dropped rows or hit its cap writes one `LOG_WARNING` with the count. An answer that is no JSON or no list is an error sentence, which the session turns into `Offline` or `Refused` (never into an empty list).
- **Caps** (`kMaxTodo*`) bound the rows, the tags and links of an entry and every text (cut at a character boundary).
- **`context`** is kept as compact JSON text with sorted keys; one past `kMaxTodoTextBytes` is left out (JSON cannot be cut), and one that is no object is none.
- **A refusal** (`ParseTodoRefusal`) is the `detail` of an error body (a string, or the `msg` of each validation item), cut, control characters as blanks; with none it is empty and the caller names the HTTP status. An HTML page is never shown.
- **`WriteTodoNewEntry`** is the body `todo.py add` sends: sorted keys, never `null`, `context` as an object; a tag the store lacks goes in `newTags`.

## The form's rules

`TodoForm` is what the "New entry" form decides, pure. An id is a slug of the title (`MakeTodoEntryId`: ASCII letters and digits, so a Cyrillic title gives `entry`; a taken id gets `-2`, ...). `ClassifyTodoTags` sends the tags the store has to `tags` and the rest to `newTags`. `CheckTodoNewEntry` never quotes the person's text. `ChooseDefaultArea`: the area named like the active game, else `engine`, else the first not stopped.

## The context

`BuildTodoContext(TodoContextInput)` is the `context` object of a new entry: `node`, `asset`, `scene`, `game`, `branch` and `commit` (the engine's checkout: `ReadGitBranch`, `ReadGitCommit` from `EngineRepositoryStart()`), `screenshot` and `log`, the keys `todo.py add --context-file` names; an empty text is left out. The input is plain strings.

- **What never goes:** the token, the picture (only the **path** of the last capture) and what the preview does not show.
- **Bounds:** every text and the whole stay within the `kMaxTodoContext*` and `kMaxTodoTextBytes` caps (the log loses its oldest line first); control characters are blanks.
- **`FormatTodoLogTail`** takes the last records of a `LogHistory` that are not `Debug`; the preview shows it and the person may switch the context off.
- **One source:** `TodoContextSource` gathers the input (the node and scene read at the call, the asset set by the model, the branch and commit read again each time, never cached across a checkout switch). The preview, the queued entry and `editor_context` all call it; `TodoPanelModel` registers the method for its lifetime, whatever the tab shows (`.claude/rules/control-editor-api.md`).

## The outbox

What the person filed and the store has not taken is the outbox (`TodoOutbox`, pure state): an offline store, a closed editor or a refusal loses nothing. An item is `Waiting`, `Sending` or `Refused` (never retried by itself: the person retries, edits or discards it). One id is queued once, at most `kMaxTodoOutbox` items; the caller sends the oldest `Waiting` one **while the tab is open** and writes the file when `GetVersion()` moves.

- **The file** `todo-outbox.json` (`widgets-module.md`): `{"entries": [<the body of WriteTodoNewEntry, plus `refusal`>], "version": 1}`, written with `WritePrivateFile`. It holds the person's text: private like `todo-login.json` (one others can read is refused and not written over) and **never in a log line or a sentence**. `Sending` is not written: after a crash the item is `Waiting` again and the store, which refuses a used id, has the last word.
- **Nothing is dropped silently:** a file that does not parse, is over `kMaxTodoOutboxFileBytes`, holds no list or has a newer `version` is moved to `todo-outbox.json.bad` (`.bad.2`, ...; never over an earlier copy) and the outbox starts empty; rows that are no entry, repeat an id or pass the limit are left out and the file is copied the same way, and `TodoOutboxLoad::notice` says so.
- **The file is one the editor reads back:** `Add()` refuses an entry when the waiting ones would fill over half of `kMaxTodoOutboxFileBytes`; `WriteTodoOutbox` refuses a text over it.

## The sign-in

`todo-login.json` in the editor's user folder (`EditorUserDirectory()`; `widgets-module.md`, "Per-user files") holds `url`, `token` and `name`, the keys of the file `todo.py login` saves: the person's own token. Deleting it signs out.

- **Private like `mcp-token`:** written with `WritePrivateFile`; a file others can read (`IsPrivateFile`) is refused with a sentence that names it. An error never quotes the text.
- **The token never reaches a log or a message:** it lives in `TodoSecret`, which formats as `<token>`; `Reveal()` is for the code that builds the request.
- **`CheckTodoAddress`** is the `service_address` rule of `tools/todo/bagitodo_cli.py`: `https://host[:port]`, or `http://` to `localhost` / `127.0.0.1` only, no path, query, fragment or user name. A token goes only to an address that passes: on read, on write, in `HttpClient::Send`.
- **Import:** `ImportTodoCliLogin` reads `todo.py login`'s file (`ResolveTodoCliLoginPath`: `$TODO_LOGIN_FILE`, else `$XDG_CONFIG_HOME/bagitodo/login.json`, else `~/.config/bagitodo/login.json`); the caller stores it with `WriteTodoLogin` on the person's command. It never reads a checkout's `.env`. Unknown keys of `todo-login.json` are kept.

## The sign-in in the editor

`TodoSignInFlow` is the device code flow of `todo.py login`, done by the editor itself (no Python needed): a pure state machine over seconds the caller passes (`Idle`, `Starting`, `Waiting`, `Polling`, `Done`, `Failed`, `Cancelled`). `TodoSession::StartSignIn(address)` drives it, `TodoPanelModel` commands it (`todo.signIn`, `todo.signInCancel`, the field `loginAddress`).

- **Requests:** `POST /api/v1/login/start {host}` and `login/poll {secret}` use the session's one slot and transport with an **empty token** (no `Authorization` header), to the flow's checked address. The answers follow "The store's answers": a code or secret over its cap is an error, not a cut; the interval is clamped to 1..30 s, `expiresIn` to 30..1800 s. **A 200 that is neither `pending` nor a token fails the flow**, it never polls on. A request with no answer ends the flow, as in the CLI. `Update()` polls when `ShouldPoll(now)` and `Expire(now)` ends the flow with the code's life.
- **The page** is a remote program's text and opening it starts a browser: `ClassifyTodoLoginPage` shows it only as printable ASCII within the cap, `https://` (or `http://` to this machine), no user name; the model opens it once, and only when scheme, host and port are the store's own. Another page is not opened; the code is shown and the line says so.
- **Secrets:** the secret and the token live in `TodoSecret` only, the secret is dropped when the flow leaves Waiting and Polling, and no log line, sentence, getter or `Format` shows either; a store text that holds the secret is replaced.
- **The end:** on `Allowed` the session writes `todo-login.json` first, then `ReloadSignIn()` and `Refresh()`; a failed write ends the flow with the writer's sentence. `StartSignIn` refuses before any request when a sign-in exists, a request is in flight or `todo-login.json` is unusable. A panel that closes cancels a running flow (the address stays), as do a new model, `ReloadSignIn()` and `SetTransport()`.

## The session and the transports

`TodoSession` (a `Singleton`, main thread only) outlives the panel. It owns an `ITodoTransport` (the desktop's is made on the first request) and the sign-in; its state is `NoSignIn`, `Idle`, `Loading`, `Ready`, `Offline` or `Refused`, with a sentence in `GetStatusText()`.

- Nothing is sent without a sign-in; `ReloadSignIn` reads the file again, `GetVersion()` says when to rebuild.
- **One request in flight.** Meanwhile `RequestEvents()` returns false and `SubmitNewEntry()` says why. Every request has a tag; `ReloadSignIn()`, `SetTransport()` and `Drop` cancel the one in flight, so its late reply is dropped (a submit dropped so ends as `Offline`). A `Refresh()` during a poll or a history read runs when that reply is taken; during a refresh or a submit it does nothing.
- **`Poll()`** asks the entries alone with the last `ETag` and never sets `Loading`; a 304 moves no version. Before the first load it is a `Refresh()`.
- **`RequestEvents(id)`** reads `/api/v1/entries/<id>/events` into `GetEvents()` (oldest first) with its own `TodoEventsState` (`Failed` has `GetEventsText()`, never a body); it never changes `GetState()` or the rows: a history that does not load is not an offline store.
- **A refresh** asks `/api/v1/areas`, `/api/v1/tags` (`GetTags()`), then `/api/v1/entries` for the statuses but `closed` with the last `ETag`: a 200 replaces the rows and moves the version, a 304 changes nothing (areas and tags move it only when they differ). `Offline` is a connect, TLS, timeout or protocol failure, an answer that does not parse (the old rows stay) and a 5xx; `Refused` a 4xx with the store's `detail`. The next `Refresh()` recovers from either.
- **A new entry** is one `POST`: 200 or 201 is `Done`, a 4xx `Refused` (with the `detail`), the rest `Offline`.
- **`HttpTodoTransport`** has one thread (started with the first request), one request at a time, and calls `WakeMainLoop()` after the reply is in place; its destructor cancels and joins. The token lives only inside the worker's call.
- **`NullTodoTransport`** is for a build with no `RemoteControl`; the web editor (`editor-todo-web`) sets its own transport over `fetch`.

## The tab's model

`TodoPanelModel` is what `TodoPanel.xml` binds to through `TodoPanelView`: the fields the controls write, and what the model writes (the lists, `contextPreview`, `formError`, `stateText`/`stateStyle`, the bools of each block, `pending` rows). It reads the form again in each `Update` and never caches a bound field.

- **Every entry goes through the outbox.** `todo.send` checks the form, makes the id (not one of the session's entries, the outbox or the ids taken back with `todo.edit`, which the store may hold), splits the tags against `GetTags()`, builds the context when attached, queues it with `inbox = true`, writes `todo-outbox.json`, and only then clears the form. A queue or a write that fails keeps the form and says why; a file that could not be read is never written over. `todo.edit` takes only a refused entry, into an empty form.
- **When it sends.** In `Update`, only while the panel is open: the oldest `Waiting` entry, when the session is signed in and idle. After an offline try the next waits `kTodoRetrySeconds` (`todo.sendNow` and `todo.refresh` skip it). `Done` removes the entry, rewrites the file and refreshes the session, `Offline` makes it `Waiting`, `Refused` keeps the text and the store's sentence. `todo.signIn` and `todo.signInCancel`: "The sign-in in the editor".
- **A chat window's File button** (`TodoNewEntryRequestEvent`, emitted only while a Todo panel is registered: a chat window never creates it; answered with the panel open or closed): the model opens the panel through `EditorPanelRegistry`, sets `selectNewEntryTab` (`PanelTab::selectRequestBind`; cleared by the tab, and by the model when the panel closes) and adds the line `From the Terminal tab "<title>" (<program>).` to the body, after a blank line when the person typed text.
- **The preview moves only on** the selection events (a flag: their pointers are valid for the event only), `AssetSelectedEvent`, the active game and scene, the log history's version, the serial of `GetLastViewportCapture()` and the attach switch.
- **The default area** is chosen when the areas are known, until the person chooses one; a choice the store no longer lists is dropped. With no area ever read and a sign-in present, the one offered is the active game's name, else `engine`, so an offline tab can still queue an entry. The sign-in is reloaded only while nothing is in flight; the state line is `Signed in as <name> at <address>`.

## The panel asset

`config/panels/TodoPanel.xml` (id `Todo`, `view.todo`, hidden at start, `titleBind` the model's `windowTitle`) is a `PanelTabs` over three sources: `todo` (`TodoPanelModel`), `entries` (`TodoEntriesModel`, second: the model that sends a waiting entry wins the frame's one request slot) and `workers` (last: it asks the store for nothing). "New entry" (`selectRequestBind` `todo.selectNewEntryTab`): the state line (a `PanelText` per `stateStyle`), then while `showSignIn` the address field, Sign in and Cancel, the code, the page and the flow's line (a `PanelText` per `signInStyle`), the CLI-import button, the form, the "Context" preview and Send, then the pending table whose buttons take the row's `id`. "Entries" repeats the state line and the sign-in block (ids prefixed `e`, bound to `todo.*`), then the controls, the list and the card. "Workers" is `visible="workers.available"` and writes `workers.shown` through `selectedBind`. A condition reads a bool, not whether a text is empty, hence the `has*` fields. It is in `kNotInBrowser` (`view.todo`, `todo.`), `GetPhonePanelTable` (hidden) and `GetWorkspacePanels`, and the View menu names it.

## The Entries tab

`TodoEntriesModel` is the list, the filters and the card of one entry over what `TodoSession` holds (`GetEntries()` carries the bodies, so a card needs no request). **It writes nothing to the store:** the editor cannot tell what the token's permissions allow. `closed` entries are not loaded. It answers only `todo.entries.select`, `.clearFilters`, `.openDashboard` and `.startAgent`, and only while open. `.startAgent` takes no argument: with a card it emits `TodoStartAgentRequestEvent` for the selected entry (`TerminalChatsWidget` opens a chat window with the id in its field; the card writes nothing); the refresh button is the form's `todo.refresh`.

- **Filters** (`FilterTodoEntries`, pure, the store's order kept): *Mine* is `filedBy` equal to the sign-in's name; status (Inbox is the `inbox` flag); area; tag; *About here*: `context.node` is the primary selected node's path or `context.asset` the selected asset (`TodoSelectionWatch`; the box is cleared while neither is known); a search over id, title, summary, status note, tags and body, **ASCII case-insensitive only**, not the context.
- **Rebuilds:** only when a key moved (the session's version, state and sign-in name, a filter, the selection watch, the selected row); a settled frame allocates nothing. A selected entry the filters hide keeps its card; one gone from the session clears it and says so in `goneText`.
- **The history** (`RequestEvents`, newest first) is asked when a row is selected and when the entry's `version` moved; a `Failed` read is not asked again before. A reply for an earlier selection is not shown.
- **The poll:** only while the panel is open and the session is `Ready` or `Offline` with nothing in flight: `Poll()` every `kTodoPollSeconds`, or at once when the signal file changed, never oftener than `kTodoMinPollGapSeconds`. The signal file is `ResolveTodoChangedPath`'s (`tools/todo/CLAUDE.md`, "Settings"), looked at once per `kTodoSignalCheckSeconds` by `TodoChangeSignal`; it tells of changes made on this machine only.
- **Open dashboard** opens `<address>/app/roadmap?area=<area>` (`MakeTodoDashboardUrl`; empty for an address `CheckTodoAddress` refuses) with `OpenTodoUrl`; a failure is the `notice`.

## The Workers tab

`TodoWorkersModel` is a read-only table of `worker.py list --json --store --usage`, the VS Code panel's command (`tools/todo/CLAUDE.md`), only where `tools/todo/worker.py` lies beside the engine (a checkout, or a game's `engine/`); else `available` is false and the tab is not drawn. **It starts nothing but that command** (no pause, stop or queue).

- **The read** is a `ChildProcess` (`ITodoWorkersSource`; the main thread only polls), one at a time, with a timeout and a cap. The program is `python` on Windows and `python3` elsewhere (`$BAGI_PYTHON` wins), **never `EnginePython()`**: `pythonw` has no standard output. The working directory is the checkout root, or a game's own when the script lies in its `engine/` (`ResolveTodoWorkersRoot`): the CLI reads that checkout's `.env`, whose token is the checkout's, never the editor's sign-in; without one the answer says `store: off`. The child's output is never logged.
- **The answer** is parsed by `ParseTodoWorkers` as "The store's answers" say (a row needs a `name`).
- **When it asks** (`Update`, only while the panel is open, the source available and the tab shown): at once on the first show; when the signal file changed (not oftener than `kTodoWorkersMinGapSeconds`); `kTodoWorkersPollSeconds` after the last answer; on `todo.workers.refresh` (skips the gap, never a second child). A tab that is not drawn writes nothing, so the model clears `shown` itself when the panel closes; hiding the tab or closing the panel ends a running child. A failed read keeps the old rows and sets `errorText`.
