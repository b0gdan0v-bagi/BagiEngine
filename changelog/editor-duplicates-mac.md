# One rule for what counts as this machine's address

- Version: 1.89.17
- Entry: editor-duplicates-mac
- Date: 2026-12-28
- Bump: patch

## Changed
- Remote control: the servers, the origin check and the HTTP client split `host[:port]` and recognise this machine (`localhost`, `127.0.0.1`, `[::1]`) by the same functions of `RemoteControl/HostAddress.h`. The servers admit the same hosts as before.
- Control API: `list_types` and `describe_type` refuse an unknown parameter with the text the other methods use, "'x' is not a parameter of list_types: it takes ...". The error code stays `invalid_params`.
