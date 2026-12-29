# The Todo tab

The editor's way to the todo store: file an entry and read the entries without an agent. Editor code only (`BE_EDITOR_WIDGET_FOLDERS`, `.claude/rules/widgets-module.md`): no editor, no folder and no tests. The panel is `config/panels/TodoPanel.xml` over `TodoPanelModel`, `TodoEntriesModel` and `TodoWorkersModel`. HTTP client: `RemoteControl/CLAUDE.md`, "The HTTP client".

## The store's answers

The service is a remote program and may change: every reader tolerates what it does not know and bounds what it keeps. The shapes are what `todo.py --json` prints.

- **No DOM:** a `JsonTape` and the checked helpers of `Control/ControlParams.h` (`.claude/rules/json-tape.md`).
- **A key this build does not know is ignored; a missing optional key, `null` and a wrong type of an optional key are the default.** A row without what identifies it is dropped, and a list that dropped rows or hit its cap logs one warning. An answer that is no JSON or no list is an error sentence, never an empty list.
- **Caps** (`kMaxTodo*`) bound the rows, the tags and links of an entry and every text (cut at a character boundary). `context` is kept as compact JSON text; one over the cap (JSON cannot be cut) or no object is left out.
- **A refusal** (`ParseTodoRefusal`) is the `detail` of an error body, cut, control characters as blanks. An HTML page is never shown.
- **A text shown on one line** (a history line, a label of the Workers tab) has its control characters as blanks (`ReadTodoLine`); bodies, summaries and titles of entries stay as read.
- **`WriteTodoNewEntry`** is the body `todo.py add` sends; a tag the store lacks goes in `newTags`.

## The context

`BuildTodoContext` makes the `context` object of a new entry, with the keys `todo.py add --context-file` names.

- **What never goes:** the token, the picture (only the **path** of the last capture) and what the preview does not show.
- **Bounds:** every text and the whole are capped (the log loses its oldest line first); control characters are blanks.
- **One source:** `TodoContextSource` gathers the input: the node and scene read at the call, the asset set by the model, the branch and commit read again each time, never cached across a checkout switch. An edited entry keeps the context of its first filing unless the person unticks that. The preview, the queued entry and the control method `editor_context` all call it; `TodoPanelModel` registers the method for its lifetime, whatever the tab shows (`.claude/rules/control-editor-api.md`).

## The outbox

What the person filed and the store has not taken is the outbox (`TodoOutbox`): an offline store, a closed editor or a refusal loses nothing. A `Refused` item is never retried by itself: the person retries, edits or discards it. **An item leaves only for an answer that is the entry:** any other 200 or 201 (a proxy, a maintenance page, the wrong site) is `Offline`.

- **The file** `todo-outbox.json` (`widgets-module.md`) holds the person's text: private like `todo-login.json` (one others can read is refused and not written over) and **never in a log line or a sentence**. `Sending` is not written: after a crash the item is `Waiting` again and the store, which refuses a used id, decides.
- **A row belongs to one store:** `store` is the address it was filed for, and only a row of the signed-in store is sent by itself. A row of another store, or of none (filed signed out, or by an older editor), waits for `Send now`, which takes it over to the current one: a row holds the person's text and the log tail, which must not reach a store they were not written for.
- **A `409` must never make a second copy.** `sent` is written under the send lock before the request and taken back only when the store says it did not take it; an unanswered try, a 408 or a 5xx keeps it. With no such try the entry goes on under the next id, a few times, then `Refused`; with one it is `Refused` at once, since the store may hold this very entry. `store` and `sent` are the file's alone, never in the request.
- **An edit replaces, it does not take out:** `todo.edit` copies a refused row into the form and the row stays. `todo.send` removes it and adds the edited one under a new id in one change, so a closed editor or a failed write keeps the old one; a row that is no longer `Refused` stops the send.
- **Nothing is dropped silently:** a file that cannot be used is moved to `todo-outbox.json.bad` (never over an earlier copy), a file with some bad rows is copied the same way, and the person gets a notice.
- **The file is one the editor reads back:** `Add()` refuses an entry well before the file reaches the size the reader takes.

## The sign-in

`todo-login.json` in the editor's user folder (`widgets-module.md`, "Per-user files") holds `url`, `token` and `name`, the keys of the file `todo.py login` saves: the person's own token. Deleting it signs out.

- **Private like `mcp-token`:** written with `WritePrivateFile`; a file others can read is refused with a sentence that names it. An error never quotes the text.
- **The token never reaches a log or a message:** it lives in `TodoSecret`, which formats as `<token>`; `Reveal()` is for the code that builds the request.
- **`CheckTodoAddress`** is the `service_address` rule of `tools/todo/bagitodo_cli.py` less an IPv6 literal, which the HTTP client cannot reach: `https://host[:port]`, or `http://` to this machine only, no path, query, fragment or user name. A token goes only to an address that passes: on read, on write, in `HttpClient::Send`.
- **One file code** (`SignInFile.h`) for this file and `artgen-gpu-login.json`: the privacy check, the `url` and `token` keys, the private write.
- **Import:** `ImportTodoCliLogin` reads the file `todo.py login` saved, the first step of Sign in. Never a checkout's `.env`.

## The sign-in in the editor

`TodoSignInFlow` is the device code flow of `todo.py login`, done by the editor itself: a pure state machine that `TodoSession` drives and `TodoPanelModel` commands.

- **`todo.signIn` is the one way in:** (1) the CLI login, when valid and the address field is empty or names its `url` (a typed other address wins: that store's browser flow), stored at once with no request; (2) else the flow with the field; (3) else a notice to type the address under Advanced. The field is filled only while empty.
- **A rejected sign-in** (a 401 to any signed request, a 403 to the areas) is not the entry's fault: waiting entries stay waiting, nothing is sent by itself and the tab offers Sign in over `todo-login.json`. There the CLI login counts only with another token, and an empty field means the rejected store. A file another editor has written since is not replaced.
- **Requests** (`login/start`, `login/poll`) use the session's one slot with an **empty token**, to the flow's checked address. The answers follow "The store's answers": a code or secret over its cap is an error, not a cut. **A 200 that is neither `pending` nor a token fails the flow**, it never polls on.
- **The page** is a remote program's text and opening it starts a browser: `ClassifyTodoLoginPage` shows only a plain `https://` address (`http://` to this machine) with no user name, and the model opens it once, only when it is the store's own. Else the code is shown alone.
- **Secrets:** the secret and the token live in `TodoSecret` only, and no log line, sentence, getter or `Format` shows either; a store text that holds the secret is replaced.
- **The end:** on `Allowed` the session writes `todo-login.json` before it reloads the sign-in; a failed write ends the flow with the writer's sentence. A flow starts only when its result could be saved: an unusable `todo-login.json` refuses it before any request. A panel that closes cancels a running flow.

## The session and the transports

`TodoSession` (a `Singleton`, main thread only) outlives the panel.

- **The same sign-in read again changes nothing** (the panel opens; no request in flight): rows, `ETag`, state and rejection stay.
- **Nothing is sent without a sign-in. One request in flight;** a late reply to a cancelled one is dropped by its tag.
- **The history** of an entry (`RequestEvents`) has its own state: one that does not load is not an offline store and never changes `GetState()` or the rows.
- **`Offline`** is a transport failure, an answer that does not parse (the old rows stay), a 5xx, a 408 or a 429; **`Refused`** any other 4xx. The next `Refresh()` recovers from either.
- **Transports.** The token lives only inside the call of `HttpTodoTransport`'s thread. `NullTodoTransport` is for a build with no `RemoteControl`; the browser editor has no Todo tab yet (`editor-todo-web`).

## The New entry tab

- **Every entry goes through the outbox.** `todo.send` checks the form, makes an id not known to be taken (by the open entries, the outbox or one taken back with `todo.edit`), queues with `inbox = true`, writes the file, and only then clears the form. A queue or a write that fails keeps the form and says why; a file that could not be read is never written over. The id is an ASCII slug of the title; a title with no ASCII letter or digit (a Cyrillic one) takes the date and random digits, since a closed entry keeps its id and the list does not show it. A sentence about a bad form never quotes the person's text.
- **When it sends:** only while the panel is open, the oldest `Waiting` entry of the signed-in store, when the sign-in is not rejected and the session is idle; an offline try waits before the next (`todo.sendNow` and `todo.refresh` skip the wait). The order of the sources in the asset matters: `todo` comes first so that the model that sends wins the frame's one request slot, `workers` last since it asks the store for nothing.
- **A chat window's File button** (`TodoNewEntryRequestEvent`) fills the form and never opens the panel: the person opens it.
- **The preview** is rebuilt on events only; the pointers of the selection events are valid for the event only, so the handler just sets a flag. A rebuild reads files (the checkout's `.git`), so the log alone asks for one only with a new record that is not `Debug`, while the tab is shown and no more often than a time limit. A dock tab covered by another is not detected: the limit covers it.
- **The default area** (`ChooseDefaultArea`: the one named like the active app first) is offered until the person chooses one. With no area ever read and a sign-in present, the offered one is the active app's name, else `engine`, so an offline tab can still queue.

## The Entries tab

`TodoEntriesModel` is the list, the filters and the card of one entry over what `TodoSession` holds (the rows carry the bodies, so a card needs no request). **Until the store has answered nothing is judged:** a selection is called gone, and an area or tag filter dropped, only in `Ready`. **It writes nothing to the store:** the editor cannot tell what the token's permissions allow. `closed` entries are not loaded. It answers its commands only while open; `.startAgent` emits `TodoStartAgentRequestEvent` for the selected entry and writes nothing. `todo.entries.select` with an unknown id does nothing.

- **Filters** (`FilterTodoEntries`): *Mine* is `filedBy` equal to the sign-in's name; *About here* matches `context.node` with the primary selected node or `context.asset` with the selected asset; the search is **ASCII case-insensitive only** and skips the context.
- **Rebuilds** only when a key moved; a settled frame allocates nothing. A selected entry the filters hide keeps its card; one gone from the session says so.
- **The history** is asked when a row is selected and when the entry's `version` moved. A `Failed` read of the same version is not asked again by itself (no loop against a store that says no): a click on the row or reopening the panel asks again. A reply for an earlier selection is not shown.
- **The poll** runs only while the panel is open and the store is `Ready` or `Offline`: periodically, and sooner when the signal file changed (`tools/todo/CLAUDE.md`, "Settings"). That file tells of changes made on this machine only.

## The Workers tab

`TodoWorkersModel` is a read-only table of `worker.py list --json --store --usage` (`tools/todo/CLAUDE.md`), only where `tools/todo/worker.py` lies beside the engine (a checkout, or an app's `engine/`; never taken from the open project); else the tab is not drawn. **It starts nothing but that command.**

- **The read** is a `ChildProcess` the main thread only polls, one at a time, with a timeout and a cap. The program is `python` on Windows, `python3` elsewhere (`$BAGI_PYTHON` wins), **never `EnginePython()`** (`pythonw` has no standard output). The child's output is never logged.
- **Whose store:** the working directory is the checkout root, or an app's own when the script lies in its `engine/`, so the CLI reads that checkout's `.env`. Its token is the checkout's, never the editor's sign-in.
- **It asks** only while the panel is open and the tab shown; hiding the tab or closing the panel ends a running child. A failed read keeps the old rows.
