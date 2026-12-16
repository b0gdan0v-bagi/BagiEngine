# BECore/Mcp: the editor's MCP server without its transport

What an agent's MCP client says, answered over the control service, with no sockets and no Python. The HTTP server is in `RemoteControl` (`src/Modules/RemoteControl/CLAUDE.md`, "The local HTTP server").

| File | Purpose |
|------|---------|
| `McpTable` | `assets/mcp/editor.json` read once: tools, guide topics, hints, instructions, the chat's prompt and denied built-ins. Immutable, ref-counted, any thread |
| `McpProtocol` | `HandleMcpMessage()`: one JSON-RPC message to one answer, or none |

## The table is the allowlist

`tools/list` and `tools/call` know the tools of the table and nothing else, so the control methods it does not name (`quit`, `call_method`, `set_property`, `batch`, `doc_*` beyond those listed, a game's own) cannot be reached over MCP. The file is generated from the Python definitions and the short texts of `bagi_native_texts.py`, not from the tools' docstrings (`tools/control/CLAUDE.md`, "The editor's own MCP server"), and `McpBudgetTest` holds its size.

`McpTable::LoadEngine()` reads it from the **engine's** layer of `assets` only, never a game's, a project's or a content overlay's: a downloaded project must not add tools or rewrite the guide an agent follows.

## The protocol

- `initialize`, `ping`, `tools/list`, `tools/call`; no batches, no session, no server-to-client messages. A newer revision's opening (`server/discover`) is "method not found", which makes such a client fall back to `initialize`.
- A notification does nothing, a `tools/call` without an `id` too.
- An unknown tool and a bad shape are JSON-RPC errors. A refusal of the editor is a **result** with `isError` and the text `code: message` plus the hint of the code, which is what a model can act on.
- `tools/call` passes `arguments` on as the params of the method, with the table's renames; a `null` argument is left out unless the schema requires it (`scene_move_node.parent`: the scene root). The method judges the values.
- A row's `run` says how a call is answered: the method's result as JSON, a guide topic of the table, the method's picture, or (`script_guide`) the method's text as it is, after the table's `scriptGuide` when the call named no type.
- A transport may stand round the post of a call (`McpCallGuard`): post calls of its own around it, or refuse it by not running the post, which the protocol answers as a refused result.
- A call answers when the control service does, after frames for a deferred one, on the main thread; a destroyed service never answers, so the transport bounds its wait.

Tests: `McpProtocolTest`, `McpToolMethodsTest` (every tool is a registered method; apart because two methods come from editor widgets). `McpBudgetTest`: the bytes of `tools/list` and `instructions` of the engine's table.
