# HTTP and WebSocket connections follow one set of rules; a response that is too large is answered, not cut off

- Version: 1.89.10
- Entry: remote-control-http
- Date: 2026-12-28
- Bump: patch

## Changed
- Control API: a response too large for the send queue comes back as the error `response_too_large` under the same id, and the client stays connected. Before, the connection was dropped. The call itself has run: ask for less.
- Remote control: the control server, the room server and the WebSocket client read HTTP headers as strictly as the HTTP server does. A blank before the colon, a control character in a value or lines after the empty line are refused (400 from a server).
- Remote control: a client refused at the WebSocket port gets its answer even when it was still sending.
- Room server: a client whose message can never fit the send queue is still dropped, and the log now names the size.
- Windows: over `wss://`, an answer to a key update leaves before the data encrypted after it.
- MCP server: `BeginTurn()` and `EndTurn()`, which nothing in the engine called, are removed (internal API). Use an issued client, which has its own edit group.
