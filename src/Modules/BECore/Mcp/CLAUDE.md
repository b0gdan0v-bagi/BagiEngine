# BECore/Mcp: the editor's MCP server without its transport

What an agent's MCP client says, answered over the control service, with no sockets and no Python. The HTTP server is in `RemoteControl` (`src/Modules/RemoteControl/CLAUDE.md`, "The local HTTP server").

| File | Purpose |
|------|---------|
| `McpAppGuide` | `assets/mcp/app.json`, the program's own guide: where it is looked for and the strict parse of it |
| `McpTable` | `assets/mcp/editor.json` read once: tools, guide topics, recipes (the sections of the topics), prompts, hints, instructions and the script prose (`scriptGuide`, a required member). Immutable, ref-counted, any thread |
| `McpAppIdentity` | what the program says of itself: name, version, the project's name and description, read from the content roots |
| `McpProtocol` | `HandleMcpMessage()`: one JSON-RPC message to one answer, or none |
| `McpAppCard` | the text of `guide("app")`: the `app_card` request and the card put together from the identity, the topics of the program's guide and its reply, pure over text |
| `McpHowtoLive` | the editor's part of `howto`: the one `batch` request and the reader of its reply, pure over text |

## The table is the allowlist

`tools/list` and `tools/call` know the tools of the table and nothing else, so the control methods it does not name (`quit`, `call_method`, `set_property`, `batch`, `doc_*` beyond those listed, an app's own) cannot be reached over MCP. The file is generated from the Python definitions and the short texts of `bagi_native_texts.py`, not from the tools' docstrings (`tools/control/CLAUDE.md`, "The editor's own MCP server"), and `McpBudgetTest` holds its size.

`McpTable::LoadEngine()` reads it from the **engine's** layer of `assets` only, never an app's, a project's or a content overlay's: a downloaded project must not add tools or rewrite the guide an agent follows.

## The program's own guide

`LoadEngine` joins `assets/mcp/app.json` (written by `tools/control/export_app_guide.py`) to the engine's topics and recipes. A model follows that text, so `FindMcpAppGuide` takes it from the program alone: its own content roots without the engine's and without any root that holds `project.xml` (a package made from a project keeps the project, whose author is not the program's, in `content/app`), of several the highest, read as a file of the root. Never `ResolvePath` or a mount point, where a project folder or a content overlay above would answer.

It can add topics and recipes and nothing else: a file with another key, the name of an engine's topic or a broken bound is left out **whole**, so that an author does not find half a guide served. The server starts with the engine's table all the same, logs one error line and says why in the card (`guideError`). The card lists what is in as `guide: [{topic, summary}]`.

## What a project may say

What a project may say reaches a model as `McpAppIdentity` only, and `LoadEngine` puts the program's name into `instructions`, a line after the first. That name is somebody else's text inside instructions a model obeys, so it is quoted, one bounded line and holds no quote of its own.

## The protocol

- `initialize`, `ping`, `tools/list`, `tools/call`, and `prompts/list`, `prompts/get` when the table has `prompts`; no batches, no session, no server-to-client messages. A newer revision's opening (`server/discover`) is "method not found", which makes such a client fall back to `initialize`.
- A notification does nothing, a `tools/call` without an `id` too.
- An unknown tool and a bad shape are JSON-RPC errors. A refusal of the editor is a **result** with `isError` and the text `code: message` plus the hint of the code, which is what a model can act on.
- `tools/call` passes `arguments` on as the params of the method, with the table's renames; a `null` argument is left out unless the schema requires it (`scene_move_node.parent`: the scene root). An argument the schema's `properties` lacks (a `null` one too) is refused before anything is posted or guarded, for every `run` kind: a result with `isError` and `invalid_params: <tool> has no argument '<name>'; it takes: ...` (the model-facing names, `none` for a tool with no property), so a misspelt name never passes unseen. The method judges only the values. A row's `defaults` (text arguments, `doc_list.scope`: `app`) are added when the client gave none or `null`; the Python tool sends the same ones.
- A row's `run` says how a call is answered: the method's result as JSON, a guide topic of the table, the method's picture (then its `note`, if it has one, as a text content), or (`script_guide`) the method's text as it is, after the table's `scriptGuide` when the call named no type; `howto` answers from the table's recipes.
- A row may carry `next` (the call that likely follows) and `nextWhen` (a member of the answer that must be there, neither `null` nor `false`). A successful answer of a `call` row that is a JSON object gets the member `next` last; errors (they have hints), arrays, texts, pictures and the other kinds, and an object with its own `next`, are answered as they are. A `nextWhen` without `next`, or either that is no text, is a wrong table. `next` is not in `tools/list`: the model reads it only after a call.
- `guide(topic, recipe)` answers one recipe's text, `recipe` its slug or else its title (ASCII case ignored, as `bagi_guide.read`); an unknown recipe lists the topic's slugs, `recipe` with no `topic` is `invalid_params`. A table without `recipes` still parses.
- `guide("app")` is no topic of the table (`Parse` refuses one of that name) and has no recipes: it is the card of the program, `McpAppIdentity`, the topics of its own guide, the documents and panels `app_card` answers and, of the project notes, only that there are some, asked through the guard as `howto` asks its live part, so a refused post or the Play run mode leaves the identity and a note. It opens with a line saying that what follows is data: names of documents come from content and projects.
- `howto(query)` answers from the table's recipes without an editor: the best 5 recipes `{topic, recipe, title, snippet, read}` and `total` (recipes alone), ranked by the rule of `tools/control/CLAUDE.md` ("The editor's own MCP server"), which `AnswerHowto` repeats with the Python one (ASCII lower-casing). A query with no word of 3 bytes is `invalid_params`.
- **`howto` also asks the editor** (`McpHowtoLive`): one `batch` (`continueOnError`) of `editor_commands` and `list_types` per each of the first 3 words, posted through the guard as a call of the tool `howto`. It adds `commands` (a word in the `id` or `label`) and `types`, at most 3 each, ranked by how many words found a row. The live part never fails the call: no editor (Play mode), a shut-down service, a guard that does not post and an unreadable reply give the guide's answer alone. `hint` and `topics` come only when no recipe, command or type was found. The Python `howto` is guide-only.
- **Prompts** (`prompts` of the table, optional; Claude Code lists them as `/mcp__<server>__<name>`): a row is `{name, title, description, argument: {name, description}, intro, reads: [{topic, recipe}]}`, and `Parse` refuses a missing member, a duplicate name, empty `reads` and a read that names no recipe. `prompts/get` answers one user message: the intro, `Request: <text>` when the one optional argument is given, then the text of each read recipe, joined by a blank line, so the guide stays the one source. `-32602` (naming the prompts) for an unknown or missing `name`, an argument the prompt does not take, a value that is no string or is over `kPromptRequestMaxBytes`. The request is the client's text: never interned, never a format string. A table with no `prompts` serves neither method and advertises no `prompts` capability. Needs no editor and no guard; not journaled (the journal is of `tools/call`).
- A transport may stand round the post of a call (`McpCallGuard`): post calls of its own around it, or refuse it by not running the post, which the protocol answers as a refused result.
- A call answers when the control service does, after frames for a deferred one, on the main thread; a destroyed service never answers, so the transport bounds its wait.

Tests: `McpProtocolTest` (`HowtoFindsTheRecipesOfTheCommittedTable` holds the golden queries of `tools/control/tests/test_recipes.py`), `McpAppGuideTest` (the program's own guide: where it is read from and what rejects it), `McpToolMethodsTest` (every tool is a registered method; apart because two methods come from editor widgets). `McpBudgetTest`: the bytes of `tools/list` and `instructions` of the engine's table.
