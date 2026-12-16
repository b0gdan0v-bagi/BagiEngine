# MCP panel

The person's screen for connecting an agent to the editor's MCP server (`RemoteControl/CLAUDE.md`, "The editor's MCP server"): the server's state, the token holders and the setup text per agent. Editor only (`BE_EDITOR_WIDGET_FOLDERS`, `.claude/rules/widgets-module.md`). It stands apart from the Chat panel and its runner, which go away with `editor-agent-chat-remove`.

| File | Role |
|------|------|
| `McpConnectSetup.{h,cpp}` | `McpConnectAgent` (key, label), `MakeMcpConnectSetup` (the text per agent), `kMcpConnectProjectNote`, `FormatMcpCallAge`; no ImGui, no server |

## The secret rule

The token is in the text that goes to the clipboard and nowhere else: never in a view, a log line, a toast or a transcript. What the panel shows is the same text made with `kMcpConnectTokenPlaceholder`.

## McpConnectSetup

- **Every line is shell-safe.** The text is pasted into a terminal: the `export` lines run, and the file block of OpenCode and Gemini CLI is in `# ` comment lines (the person strips the marks when saving it as `opencode.json` or `.gemini/settings.json`), so a whole paste cannot break the shell. The blocks are the texts of `ProjectAgentConfig.h`, not a CLI command invented for an agent whose documentation was not run here; Claude Code's is `MakeMcpSetupText`, the one line proved on a machine.
- **Call age** is whole units of the largest size (`s`, `min`, `h`, `d`); none is "never".
