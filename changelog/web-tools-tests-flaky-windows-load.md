# Web: the test server frees a file before its answer is complete, and an upload names the step that failed

- Version: 1.80.1
- Entry: web-tools-tests-flaky-windows-load
- Date: 2026-12-26
- Bump: patch

## Changed
- `tools/web/serve.py` closes a file before it sends the last piece of it, so on Windows a folder that was just served can be removed or built again.
- The upload of a page or an app tries again when the connection times out while it is made, as it does for a refused one, and its error tells a connection that could not be made from a sending that stopped.
