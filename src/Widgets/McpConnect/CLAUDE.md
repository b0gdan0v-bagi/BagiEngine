# MCP panel

The person's screen for connecting an agent to the editor's MCP server (`RemoteControl/CLAUDE.md`, "The editor's MCP server"): the server's state, the token holders and the setup text per agent. Editor only (`BE_EDITOR_WIDGET_FOLDERS`, `.claude/rules/widgets-module.md`).

| File | Role |
|------|------|
| `McpConnectSetup.{h,cpp}` | `MakeMcpConnectSetup` (the text for an agent of the list, or for any other client), `kMcpConnectProjectNote`, `FormatMcpCallAge`; no ImGui, no server |
| `EditorAgents.{h,cpp}`, `config/EditorAgents.xml` | the list of agents: its reader and `EditorAgentCatalog` ("Agent list"); no ImGui |
| `McpConnectHost.{h,cpp}` | `McpConnectHost`, the `McpServer*` that `ControlServerHost` (`src/Application/`) sets in `StartMcpServer` and clears in `StopMcpServer`, a generation counter that every `SetServer` bumps (a restarted server is a new generation), and the number of the last client name, carried from the server that goes to the next one: a name must not repeat in a run, since a revoke and the edit history (Revert) tell clients apart by it |
| `McpTerminalEnvironment.{h,cpp}` | what a chat window gets from the host's server: `IssueMcpTerminalEnvironment` (the URL and the token of a new client `terminal-<n>`, and the generation of the server that issued it), `GetMcpServerState` (`{listening, generation, port}`), `MakeMcpServerUrl` (the one place that makes the address) and `RevokeMcpTerminalClient`, which refuses any other prefix and a generation that is not the host's now; no ImGui |
| `McpConnectPanelModel.{h,cpp}` | the model of the panel (source `mcp`, view `McpConnectPanelView`, rows `McpConnectClientRow`) and its test seam `McpConnectPanelServices`; no ImGui |
| `McpConnectSlots.{h,cpp}` | the slot `mcpConnectFocus` (ImGui): draws nothing, brings the Console window to the front once when asked |
| `config/panels/McpConnectPanel.xml` | the asset: window `MCP###McpConnect`, command `view.mcpConnect`, hidden at start, not in a browser (`EditorHost.cpp`) or a Phone page (`Hidden`) |

## The secret rule

The token is in the text that goes to the clipboard and nowhere else: never in a view, a log line, a toast or a transcript. What the panel shows is the same text made with `kMcpConnectTokenPlaceholder`.

## Agent list

The agents the editor starts and writes setup texts for, as data. The format is described at the top of `config/EditorAgents.xml`, the limits are in `EditorAgents.h`.

- **Two sources:** the engine's file, read from the engine's content root and nowhere else, and `EditorAgents.xml` of the editor's user folder over it. Never `ResolvePath`, a mount or `ConfigManager`: those give an app's or a project's file of the same name, and the list names programs the editor starts, so content from somebody else must have no say. For the same reason no control call writes it.
- **Merge:** a user entry replaces the shipped entry of its key as a whole, in its place; new keys follow. No entry can be removed.
- **A bad entry is dropped alone** (an unknown attribute or child too, so a typo is not silently ignored), so a bad user entry leaves the shipped one; a file that does not parse leaves the other source.
- **Substitutions** are one pass: `${url}` and `${hint}` in an argument, `${url}` alone in a setup part, and every other `${...}` is the program's to expand. **No token** is in the data or can be put into it: the code writes the export lines, and a program reads the variable.
- **Reading** (`EditorAgentCatalog::Refresh`) is asked for by whoever is about to show or start an agent; there is no watch, and nothing is parsed while the bytes are the same.

## McpConnectSetup

- **Every line is shell-safe.** The text is pasted into a terminal: the code writes the two `export` lines and marks every line of a `<comment>` with `# `, so a whole paste runs only the exports and the `<command>` lines. The texts come from the agent list ("Agent list"): the shipped file blocks equal those of `ProjectAgentConfig.h` (the person strips the marks when saving one). A line that was not run on a machine is never a `<command>`: Codex has no file block, and its start line, taken from its documentation and never run, is a `<comment>`. Claude Code's command is the one line proved on a machine.
- **The combo** is the agents that have a setup and then the other client, which stays in code (no program, no arguments). The model reads the list when it starts and when the panel opens, and keeps the choice by the agent's key.
- **Call age** is whole units of the largest size (`s`, `min`, `h`, `d`); none is "never".

## McpConnectHost and McpConnectPanelModel

- **The host.** The panel and the Terminal's environment read the server through `McpConnectHost`. A browser editor page has no server: `supported` is false there and in a build without remote control.
- **Rows.** The lasting client `mcp` first (`canRevoke` false: its token is the file `mcp-token`, read again at the next start), then `GetClientNames()` joined to `GetClientStats()` by name; a turn's client (`agentchat`) is in the stats and not listed. The server is asked once a second (injected clock), when it starts or stops, when the panel opens and after a command that changes the clients; the cells are written only where they differ, so a frame between polls allocates nothing. Not listening: no rows.
- **Commands** (`McpConnectPanelModel::GetCommands()`, one prefix `mcpConnect.`, only while the panel is open, none rebindable): `start` / `stop` emit `StartMcpServerRequestEvent` and `StopMcpServerRequestEvent`; `copySetup` issues `agent-<n>` once per press, builds the text for the combo's agent and copies it, and revokes the client again when the copy fails; `revoke` (argument: a name) refuses `mcp` and a name the server does not know, both with a toast, and may end a tab's `terminal-<n>` (the Terminal's own later revoke is a no-op); `showCalls` (argument: a name) is `ShowConsoleOnClient` plus the slot's focus request. `stop`, `copySetup` and `revoke` are the person's and denied to an agent (`EditorCommandAccess.cpp`): they issue or revoke tokens (`stop` drops every issued one). `start` and `showCalls` are open to it.
- **Autostart.** The checkbox writes `autostart`; the model saves it into the preferences like `PreferencesPanelModel::ApplyView` (host settings, `NotifyPreferencesChanged`, `SavePreferences`, a failed save is `error`) and follows a change made elsewhere. `PreferencesPanelModel::FollowSettings` does the same for its copy, or an open Preferences window would write the old value back.

## The asset

- **Layout.** From the top: the MCP line (status, address, Start / Stop, Autostart), the clients table (Show calls, name, last call, tool, errors, Revoke; the error text is the errors cell's tooltip, the name's tooltip says why `mcp` has no Revoke), the empty state while no server runs, then the section "External agent", closed by default (a line that a chat of the editor needs none of it, the combo, the preview, Copy setup, the project note): the setup text is for a program started outside the editor, and shown open it read as a step every person must take. The slot `mcpConnectFocus` sits after the MCP line and draws nothing. A table colours a cell only through a row field (`errorStyle`).
- **Tests** (`McpConnectPanelAssetTest`) read every binding of the shipped file over the model and click its buttons; they say nothing of the look (colours, the table at a narrow dock, the wrapped preview), which is checked by eye.
- **A chat window starts the server itself** (its "Start MCP and begin" button emits `StartMcpServerRequestEvent`); this panel is for the clients and the setup text. A window finds its token stale by `McpConnectHost::GetGeneration()` (bumped by every `SetServer`), not by a query: a revoke made here is not noticed by the window.
