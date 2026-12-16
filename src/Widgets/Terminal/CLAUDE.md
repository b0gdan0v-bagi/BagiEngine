# Terminal panel

A real program (a shell, `claude`, `opencode` or `gemini`) in a pseudo-terminal, drawn in an editor panel. **Editor only**: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`), so a game build carries neither the PTY nor libvterm (`external/libvterm`, `THIRD_PARTY_NOTICES.md`; the target `libvterm` is linked `PRIVATE` into `RuntimeModule`, and no engine header includes `vterm.h`, so the tests need no include path).

## Layers, each tested alone, none but the slot with ImGui

| File | Role |
|------|------|
| `TerminalScreen.{h,cpp}` | libvterm behind a pimpl: bytes in, cells, cursor, title, scrollback and revisions out, keys and paste in as the bytes a program expects |
| `PtyProcess.{h,cpp}` | a program in a pseudo-terminal on a thread of its own: bytes in and out, window size, exit code; no libvterm, no ImGui |
| `TerminalView.{h,cpp}` | the cells as runs per row, rebuilt for the rows that changed only; no ImGui |
| `TerminalSession.{h,cpp}` | the three together: start, per-frame `Update`, resize, typing, scroll, the state (`NotStarted`, `Running`, `Exited{code}`, `Failed{message}`); no ImGui |
| `TerminalKeyMap.{h,cpp}` | ImGui keys and modifiers to what the program gets: pure, no context needed |
| `TerminalSlots.{h,cpp}` | the slot `terminalScreen` (ImGui): draws the session it is given, owns the keyboard and the wheel while focused |
| `TerminalLaunchers.{h,cpp}` | what a tab can run (`TerminalLauncherKind`: Shell, Claude, OpenCode, Gemini): key, label, program, availability through a finder, the arguments; no ImGui, no session |
| `TerminalSettings.{h,cpp}` | `terminal.json`: the remembered launcher; no ImGui |
| `TerminalChats.{h,cpp}` | the chat list: a session and an MCP client per chat, the MCP gate (`Begin`), close requests, the revoke of every token, the list `terminal.json` restores; no ImGui |
| `TerminalChatModel.{h,cpp}` | the model of one chat window (`config/panels/TerminalChatPanel.xml`): one chat of `TerminalChats`, the MCP notice, Send, the inserts, Show calls, Revert, File; no ImGui |
| `TerminalChatWindow.{h,cpp}` | the dock window of one chat: its model, interpreter and screen slot over `TerminalChatPanel.xml` (ImGui) |
| `TerminalChatsWidget.{h,cpp}`, `TerminalChatEvents.h` | the `IWidget`: the list, a window per chat, the restore and the persisting, the answers to `TerminalChatRequestEvent` and the Todo card (ImGui) |
| `TerminalNewChatModel.{h,cpp}` | the model of the "New chat" dialog (`config/panels/NewChatPanel.xml`): the programs, greyed when missing; no ImGui |
| `TerminalTabs.{h,cpp}` | the tab list: a session and an MCP client per tab, the active tab, rename, close requests, the revoke of every token; no ImGui |
| `TerminalTabsSlot.{h,cpp}` | the slot `terminalTabs` (ImGui): the tab strip, the "+" and the launchers list |
| `TerminalRevert.{h,cpp}` | the rule of a tab's Revert over the scene edit history: how many of the newest applied steps its client authored, and the jump back; no ImGui |
| `TerminalCompose.{h,cpp}` | the compose field's rules: trim what Send pastes, append an insert under the cap, the context without the log; no ImGui |
| `TerminalPanelModel.{h,cpp}` | the model of `config/panels/TerminalPanel.xml`: owns `TerminalTabs`, shows the active tab's session through the slot, the lines and the Restart button; no ImGui |

## TerminalLaunchers and TerminalSettings

- **Arguments.** The Shell is `<shell> -l`; an agent is `<shell> -l -i -c "exec <program> <flags>"` (the login shell gives the program the `PATH` of a login profile; the one argument after `-c` is fixed text, every part through `QuoteForShell`). The flags carry `kEditorAgentHint` (it runs inside the editor, `bagi-editor` is connected, prefer its tools): Claude gets `--append-system-prompt` and `--settings '{"enabledMcpjsonServers":["bagi-editor"]}'`, which approves the project's `.mcp.json` server for this start with no prompt and no file written (checked with `claude mcp get`: pending without the flag, connecting with it); OpenCode `--prompt`, Gemini `-i` (the hint is their first prompt, one model turn; not run here). Availability is `FindProgram`, so a program the profile's `PATH` lacks fails inside the window with the shell's own message.
- **`terminal.json`** (the editor's user folder, `widgets-module.md`, "Per-user files") holds `launcher` (`shell`, `claude`, `opencode`, `gemini`: the last pick of the New chat dialog), `chats` (a list of `{id, kind, title}`, what `TerminalChats::Restore` takes) and `nextChatId`. A bad or wrong-typed value is the default, a chat entry of the wrong type is dropped alone, a title is cleaned and cut; an unknown key is kept and written back, an unreadable file is moved to `.bad` by the first write, loading never writes.

## TerminalChats

- **Ids and cap.** A chat id is a counter, never reused (also across runs: `Snapshot().nextChatId`). At most `kMaxTerminalChats` (8): `McpServer::kMaxIssuedClients` is shared with the setup line's tokens, and an evicted token would cut a live chat off silently. Titles are `<Label> <n>`, n one above the highest of that kind in the list; a chat is not renamed.
- **The gate.** `Add` makes a chat that has **not begun** and starts nothing; it refuses at the cap and for a missing program with a sentence. `Begin(id)` is the only start: the server must listen (`SetServerState`, default `GetMcpServerState` of `McpConnect/`), else `NeedsMcp` and nothing changes, a running program included. A begun chat is hung up and started again with a new client, and its old token is revoked only after the new environment is in hand. `Unavailable` (the program went missing) leaves the sentence in the view's `message` until the next `Update`.
- **Revoked once.** A client `terminal-<n>` is revoked (`RevokeMcpTerminalClient`, which refuses any other prefix) when its chat closes or begins again, its program did not start or ended (seen in `Update`, also for a chat nobody looks at), and at the destructor. The view has the name and the generation of the server that issued it (`serverGeneration`), never the token: the token is in the session's environment only.
- **Restore** (`terminal.json`) puts chats back not begun; it drops a kind that is none, a zero or repeated id and whatever passes the cap, cleans titles (`CleanTerminalChatTitle`) and keeps the next id above every id seen.
- **Close is a request** (`RequestClose`, settled by `Update`): a draw may still hold the session. A chat that does not run closes at once, a running one becomes `GetPendingClose` until `ConfirmClose` / `CancelClose`. `GetVersion()` moves with add, close and restore: what the owner persists on.

## TerminalRevert

- **A run, not a step.** `FindRevertableSteps` counts the newest applied steps (from the history's position down) whose author is the tab's client and stops at anyone else's, so a person's step never goes with it. A run because the MCP server's idle commit can split one burst into several steps. 0 when the history is bound to another scene, a group is open (the control gate refuses undo: the agent's step closes about 10 s after its last call, so Revert stays grey until then), a remote program is attached, there is no scene, or the newest applied step is not the client's. `RevertClientSteps` is `JumpTo(position - count)`: the steps stay in redo.

## The chat window's model and asset

- **One model per window.** `TerminalChatModel` (source `chat`, view `TerminalChatPanelView`) holds `TerminalChats&` and its chat's id (`SetChat` before `Initialize`: the factory makes it with the default constructor). The window hands the screen slot `GetSession()` (null while not begun) and turns `TakeScreenFocusRequest()` / `TakeConsoleFocusRequest()` (Show calls) into focus; the model runs the commands that are its own (`terminal.begin`, `closeConfirm|closeCancel` for its own pending close only, `showCalls`, `revertTab`, `send`, `insert*`, `fileTodo`), and the window runs them on it directly, since the command bus cannot say which window clicked.
- **The notice is derived each frame** from `GetServerState()` and the chat (never stored): not begun and the server off, the line and "Start MCP and begin"; not begun and listening, "Begin"; running and the server off, "MCP is off" and "Start MCP and begin" (the program is never ended because the server is off); running, listening and no client or another `serverGeneration`, "Restart with MCP" (no "MCP is off" then); an ended or failed program has its status and "Restart". At most one of the three offers; all run `terminal.begin`.
- **`terminal.begin`** emits `StartMcpServerRequestEvent` when the server is off (synchronous) and calls `Begin`; a `NeedsMcp` answer is retried for `kMcpStartWaitFrames` frames, then a toast; `Unavailable` is a toast with the sentence. `BeginIfServerListens()` is what a new window calls once (it never asks the server to start); a restored window never begins unasked.
- **Show calls and Revert** show while the chat has a client: Show calls is `ShowConsoleOnClient` plus a Console focus request (a chat with no client gets a toast); Revert is `FindRevertableSteps` over the active scene and `RevertClientSteps`, and `canRevert` is asked every frame (the history has no signal).
- **The compose field** is one per window (2047 bytes, the shared `PanelInterpreter` input buffer; an insert past it is a toast). **Send** (`canSend`: the program runs and the text is not blank) is `TerminalSession::Paste` of the trimmed text, clears the field and asks the screen focus; it never presses Enter, so the person reads the text first. The inserts append after one space: **Node path** (the Scene Editor's selection), **Asset path** (the last `AssetSelectedEvent`, or `SetSelectedAsset` from the widget for a window opened later) and **Editor context** (`TodoContextSource` through `BuildComposeContext`, read only on a click). `Insert(StringView)` is public for the Todo card's Start agent.
- **File** emits `TodoNewEntryRequestEvent` (title and program label) when a Todo panel exists, else a toast: a chat never creates or opens the Todo panel. The asset has no `command` and is listed in no `WidgetsConfig.xml`: the window makes its name (`<title>###chat<id>`).

## The windows

- **Widget.** `TerminalChatsWidget` (`<widget type="TerminalChatsWidget"/>`, in no `EditorPanelRegistry`) owns `TerminalChats` and a `TerminalChatWindow` per chat, and builds the windows in `Update` (its `Draw` is empty: `ImGuiWidget` renders the frame first). Each `Update`: the list, then the windows whose chat closed are erased (never inside a draw: the session is gone with the chat), then `terminal.json` when `GetVersion()` moved, then every window's `Update` and `Draw`. Inert without PTYs and in a browser editor. The destructor ends every program and revokes every token and **writes nothing**: a mode switch brings the windows back, not begun.
- **Asset and window.** The widget reads `TerminalChatPanel` once (`PanelAssetHolder`, reloaded in `Update` after a config event) and the windows prepare their own interpreter when its version moves. A window has its own `PanelDataSources` (source `chat`), `PanelSlots` and model, runs a clicked command on that model and emits `EditorCommandEvent` only for one it does not own. The name is `<title>[ (ended)| (failed)]###chat<id>`, made again only when the title or phase changes; a window the layout file does not know docks in the node of the window drawn before it (first use only), so it floats when that one does. The close button is `RequestClose`; the list keeps one pending close, so a second window's request replaces the first's popup. Nothing is drawn in the Phone layout (the models still run).
- **Starts.** `TerminalNewChatModel` (`terminal.newChat` opens the modal, `terminal.startChat` with a launcher key emits `TerminalChatRequestEvent`, `terminal.newChatCancel`) describes the programs when it opens and reads the last pick from `terminal.json`; it makes no chat. The widget answers the event with `Add`, a window that begins at once when the server listens and the pick written as `launcher`; a refused `Add` is a toast with the sentence. The Todo card's request opens a chat of the remembered launcher with the id in its field (nothing pasted); an empty id is a toast.

## TerminalScreen

- **Threads.** libvterm is not thread safe and every call goes through the main thread only; a PTY thread never touches the screen (it queues bytes, the main thread feeds `Write`).
- **Cells.** One code point per cell (a combining mark is dropped); the right half of a wide character is a cell of width 0. A colour is RGB or "default"; reverse video is left to the view.
- **Revisions** come from one clock, so a number is never reused: a view that remembers the number it saw knows its row is the same iff the number is. Damage is merged to whole rows at the end of each `Write`.
- **Scrollback** is a ring allocated at the constructor (a steady `Write` allocates nothing); a full ring drops the oldest line. The alternate screen never touches it.
- **UTF-8 split by a write.** libvterm decodes a character cut by the end of a write wrongly when the run began with ASCII, so `Write` holds back the cut tail (at most 3 bytes) and feeds it with the next write.
- **Keys.** `SendText(utf8, modifiers)` is typed text: Ctrl + `c` is 0x03, Alt + `x` is ESC `x`. `SendKey` is a `TerminalKey`; libvterm tracks the modes an arrow depends on.
- **Paste** is bracketed only after the program asked (`ESC[?2004h`). The payload skips libvterm's key path: line breaks become CR and every control character but tab is dropped, so the text can neither end its own bracket (ESC) nor run as keys.

## TerminalView

- **Rebuild rule.** A visible row is rebuilt only when its source (a screen row, or which scrollback line), its revision, the screen object or the screen size differ from the last `Update`. A steady `Update` rebuilds nothing and allocates nothing.
- **Runs.** Adjacent cells with the same colours and attributes are one `TerminalRun` (`col`, `cellCount`, a slice of the row's UTF-8 text); a wide character counts two cells.
- **Reverse is applied here.** The paints are `TerminalPaint`: an RGB value or a symbolic default, because the view does not know the palette and reversed default text is drawn in the background colour; the run's attributes never carry reverse.
- **Scroll offset** is the caller's (the session's), clamped by `Update` to the scrollback and 0 on the alternate screen; `GetScrollOffset` is the value used. The cursor shows only at offset 0 and when the program shows it.

## TerminalSession

- **Update** drains at most `kTerminalFrameOutputBytes` into the screen, then asks `GetExitCode` and brings the view up to date. The budget keeps a flood (`yes`) from holding the frame: the rest waits in the PTY's buffer and a leftover wakes the main loop.
- **States.** `Start` makes a new screen and view every time (a restart is `Start` again; the old program is hung up first). A program that ended is `Exited{code}`: the PTY is released, the screen keeps its last picture, typing is ignored. A failed start is `Failed{message}` with the same picture rules. Before any start everything is a no-op.
- **Scroll** is an offset in lines kept as an offset, not a place in the text: output while scrolled up leaves it alone; any typing returns to the live screen.
- **Resize** acts only when the size differs, on the screen and the PTY (SIGWINCH).

## TerminalSlots and TerminalKeyMap

- **A session is given, not owned.** The model hands the slot the active tab's session (`SetSession`; null draws nothing and takes no keys), every frame it changes, and asks the focus once for the new one. The session must outlive its time in the slot: a tab that closes is replaced in the slot first. The grid is resized to the slot's region for whichever session it holds.
- **Drawing.** The cell is the advance of `M` by the line height of the mono font (`ScopedMonoFont`); a run is a background rectangle and its text at `col` times the cell width. Bold is a brighter colour; italic and blink are not drawn. The slot calls `TerminalSession::Resize` with the child's grid every frame. The child is as high as the free room less `SetBottomReserveEm` (the compose block), never under a few rows: a panel too short scrolls.
- **The focus** is the child window's: an `InvisibleButton` under the picture takes the click (a drag moves nothing), and ImGui's own rule gives it back on a click elsewhere. A panel that is focused but not clicked in has no keyboard.
- **The keyboard** is owned while focused: every key from Tab to Oem102 is claimed (`SetKeyOwner`) **each frame**, because `DispatchEditorHotkeys` runs before the panels draw and sees the claim of the frame before; owner-aware readers (`Shortcut` with `RouteGlobal`, navigation, Escape) then skip them. `SetNextFrameWantCaptureKeyboard(true)` keeps the keys from the game and `PlatformImeData.WantTextInput` starts SDL's text input. Escape and Tab are the program's.
- **Keys and text.** Characters come from `io.InputQueueCharacters` (control characters dropped); `MapTerminalKey` keys from `IsKeyPressed` with repeat. A frame that sent a Ctrl or Alt stroke drops its characters (Option + a types another letter on macOS). Ctrl + I, J and M are unmapped. Ctrl + C is 0x03, never a copy.
- **Modifiers** are the trap: with `ConfigMacOSXBehaviors` ImGui swaps the two keys, so `io.KeyCtrl` is Cmd and `io.KeySuper` the Control key. The program's Control is `KeySuper` there and `KeyCtrl` elsewhere (`GetTerminalModifiers`); a press with the other held is the system's and is not sent. Paste is Cmd + V on macOS, Ctrl + Shift + V elsewhere.
- **The wheel** scrolls the scrollback three lines a notch, the remainder kept for a trackpad; the alternate screen has no scrollback and no mouse reporting, so a full-screen program gets no wheel.

## The panel

`config/panels/TerminalPanel.xml` over `TerminalPanelModel` and `TerminalTabs` (at most `kMaxTerminalTabs`, 8) is the old path until WP 5 replaces it with the chat windows; it shares the contracts of `TerminalChatModel` below.

## PtyProcess

- **Why not `ChildProcess`** (`BECore/Utils`): that is two pipes and no standard input; a PTY gives the program a controlling terminal and a window size.
- **Threading.** One thread (`Thread`, the lock `Pty process`, `Threading/CLAUDE.md`) `poll`s the master and a self-pipe; the main thread never waits for it. Output is read into a buffer bounded by `kPtyMaxBufferedOutputBytes`: when full the thread stops reading, the program blocks, and the next `Drain` that frees room wakes the thread. `Write` queues into a bounded buffer and refuses when it is full. `onActivity` runs on the thread of the object.
- **Exit.** The thread reaps with `waitpid(WNOHANG)` on a short tick (a grandchild may keep the terminal open), reads what is left, and only then sets the code. `GetExitCode` answers only once `Drain` has handed over the last byte, so a consumer that drains and then asks never loses the end of the output.
- **After the fork.** The child of a threaded process may call only async-signal-safe functions, so everything is made before the fork and the child only calls `chdir`, `sigaction`, `close`, `execve` and `_exit(127)`; signals are blocked across the fork and the child resets the handlers it copied (SDL ignores `SIGPIPE`). `TERM` and `COLORTERM` are the caller's `environment`.
- **Shutdown order.** The destructor wakes the thread: `SIGHUP` (then `SIGCONT`) to the program, its group and the terminal's foreground group, `SIGKILL` after `killGraceMs`; the thread reaps and ends, `join`, then the descriptors close. It never waits longer than the grace.
- **Platforms.** The real body is under `SDL_PLATFORM_APPLE || SDL_PLATFORM_LINUX` (`forkpty`: `<util.h>`, `<pty.h>` with `-lutil`); elsewhere `Start` is the error "no terminal on this platform".
