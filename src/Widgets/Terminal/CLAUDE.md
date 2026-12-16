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
| `TerminalTabs.{h,cpp}` | the tab list: a session and an MCP client per tab, the active tab, rename, close requests, the revoke of every token; no ImGui |
| `TerminalTabsSlot.{h,cpp}` | the slot `terminalTabs` (ImGui): the tab strip, the "+" and the launchers list |
| `TerminalRevert.{h,cpp}` | the rule of a tab's Revert over the scene edit history: how many of the newest applied steps its client authored, and the jump back; no ImGui |
| `TerminalPanelModel.{h,cpp}` | the model of `config/panels/TerminalPanel.xml`: owns `TerminalTabs`, shows the active tab's session through the slot, the lines and the Restart button; no ImGui |

## TerminalLaunchers and TerminalSettings

- **Arguments.** The Shell is `<shell> -l`; an agent is `<shell> -l -i -c "exec <program>"`: the program gets the `PATH` a login profile sets (an editor started from the Finder has a minimal one) and is one fixed argument, so nothing is word-split here. Availability is `FindProgram` (the editor's `PATH` and the usual home folders), so a program the editor finds but the profile's `PATH` lacks fails inside the tab with the shell's own message.
- **`terminal.json`** (the editor's user folder, `widgets-module.md`, "Per-user files") holds `launcher`: `shell`, `claude`, `opencode` or `gemini`, the last choice from the "+" list. A missing file, bad text or an unknown or wrong-typed value is the Shell; an unknown key is kept and written back, and an unreadable file is moved to `.bad` by the first write. Loading never writes.

## TerminalTabs

- **Ids and cap.** A tab id is a counter, never reused, so the ImGui id built from it stays the tab's. At most `kMaxTerminalTabs` (8): `McpServer::kMaxIssuedClients` is shared with the chat's and the setup line's tokens, and an evicted token would cut a live tab off silently. `Add` refuses at the cap and for a launcher whose program is missing, with a sentence, and issues no client.
- **One client per tab, revoked once.** `Add` and `Restart` take a new client `terminal-<n>` from the environment source; its token is revoked (through `AgentChatRunner::RevokeTerminalClient`, which refuses any other prefix) when the tab closes or restarts, its program did not start or ended (seen in `Update`, also for an inactive tab), and at the destructor. A name is revoked once; the view keeps it (`clientName`).
- **The token is not in a view.** `TerminalTabView` has the id, title, kind, phase, exit code, message, `mcpOff` and the client's name; the token is in the session's environment only, never in a view, title, log line or toast.
- **Active tab.** A new tab becomes active; closing the active one activates the right neighbour, else the left, else none. `Rename` drops control characters, cuts at 64 bytes on a character boundary, and an empty result restores the program's name (the shell's own, `zsh`, or the launcher's label); a restart keeps the person's title.
- **Close and rename are requests.** `RequestClose` destroys nothing: the screen slot draws after the strip in the same frame, so the next `Update` settles it (a tab whose program has ended closes, one that runs becomes `GetPendingClose` until `ConfirmClose` / `CancelClose`). `BeginRename` / `EndRename` and the launcher choice (`SetLauncherChoice`) are panel state kept here so the slot and the model share it; a closing tab drops the flows that named it.

## TerminalRevert

- **A run, not a step.** `FindRevertableSteps` counts the newest applied steps (from the history's position down) whose author is the tab's client and stops at anyone else's, so a person's step never goes with it. A run because the MCP server's idle commit can split one burst into several steps, and "revert what this tab did" means all; the chat's rule is one step. 0 when the history is bound to another scene, a group is open (the control gate refuses undo), a remote program is attached, there is no scene, or the newest applied step is not the client's. `RevertClientSteps` is `JumpTo(position - count)`: the steps stay in redo.

## TerminalTabsSlot and the popups

- **The strip** is a slot because the asset's own tabs are static. A tab is `<title>###tab<id>` (the label is rebuilt only when the title or phase changes; an ended or failed program says so), so the ImGui id is the tab's whatever the title. The list follows the bar's selection (`Select`); a change made in code is `SetSelected` for that frame only; tabs are `NoAssumedClosure` (a close is a request). A test finds items through the tab bar's data.
- **"+" and "v".** "+" adds a tab of `GetLauncherChoice`; "v" lists the launchers (`DescribeLaunchers` only while the list is open: it looks programs up in the file system), the last choice checked, one whose program is missing disabled with its `whyNot` as the tooltip. A choice from the list is remembered; both are disabled at the cap. An `Add` that is refused is a warning toast with the sentence (no path). The model writes `terminal.json` when the choice differs from the file's (a failed write is a log warning).
- **Popups** of `TerminalPanel.xml`: Close (`confirmClose`, `confirmText`; "Close tab" and "Keep") and Rename (`renaming`, `renameText`, a `PanelInput` with `focus` and `submitCommand`). Their commands are `terminal.closeConfirm|closeCancel|renameApply|renameCancel`; `terminal.newTab` and `terminal.closeTab` (the active tab, with the confirm) complete the table. With no tab the asset shows "No tab" and a "New tab" button (`showEmpty`); closing the last tab leaves none and the next open starts a Shell.

## TerminalScreen

- **Threads.** libvterm is not thread safe and every call goes through the main thread only; a PTY thread never touches the screen (it queues bytes, the main thread feeds `Write`).
- **Cells.** One code point per cell (a combining mark is dropped); the right half of a wide character is a cell of width 0. A colour is RGB or "default"; reverse video is left to the view (`kTerminalAttrReverse`).
- **Revisions** come from one clock, so a number is never reused: a view that remembers the number it saw knows its row is the same iff the number is. The damage is merged to whole rows and flushed at the end of each `Write`; a scroll bumps the rows it moved and a resize every row.
- **Scrollback** is a ring allocated at the constructor, so a steady `Write` allocates nothing; a line pushed into a full ring drops the oldest. The alternate screen (`ESC[?1049h`) never touches it.
- **UTF-8 split by a write.** libvterm decodes a character cut by the end of a write wrongly when the run began with ASCII, so `Write` holds back the cut tail (at most 3 bytes) and feeds it with the next write.
- **Output.** What the program must receive (keys, replies such as the cursor report `ESC[6n`) goes to the handler during the call that caused it; with no handler it is dropped.
- **Keys.** `SendText(utf8, modifiers)` is typed text: Ctrl + `c` is 0x03, Alt + `x` is ESC `x`. `SendKey` is a `TerminalKey`; what the program gets for an arrow depends on its modes (application cursor keys, `ESC[?1h`), which libvterm tracks.
- **Paste** is bracketed (`ESC[200~ ... ESC[201~`) only after the program asked (`ESC[?2004h`). The payload does not go through libvterm's key path (a line break would become what Enter sends): line breaks become CR, and every control character other than tab (DEL included) is dropped, so the text can neither end its own bracket (ESC) nor run as keys.

## TerminalView

- **Rebuild rule.** A visible row is rebuilt only when its source (a screen row, or which scrollback line after the offset moved), its revision (the row's, or the scrollback's for a scrolled-up row), the screen object or the screen size differ from the last `Update`. A steady `Update` rebuilds nothing and allocates nothing (the row vectors and text keep their capacity); a scroll by a line changes the source of every row, so it rebuilds them all.
- **Runs.** Adjacent cells with the same colours and attributes are one `TerminalRun` (`col`, `cellCount`, a slice of the row's UTF-8 text); a wide character counts two cells and its right half adds nothing. A blank cell with the default background and no underline or strike makes no run, so a space between two words splits them; the text of a run starts at `col` times the cell width either way.
- **Reverse is applied here.** The paints are `TerminalPaint`: an RGB value or a symbolic default (`DefaultForeground`, `DefaultBackground`), because the view does not know the palette and reversed default text is drawn in the background colour; the run's attributes never carry reverse.
- **Scroll offset** is the caller's (the session's), clamped by `Update` to the scrollback and 0 on the alternate screen; `GetScrollOffset` is the value used. The cursor shows only at offset 0 and when the program shows it.

## TerminalSession

- **Update** drains at most `kTerminalFrameOutputBytes` into the screen, then asks `GetExitCode` and brings the view up to date. The budget keeps a flood (`yes`, a large `cat`) from holding the frame: the rest waits in the PTY's bounded buffer, the program blocks on its full terminal meanwhile, and a leftover wakes the main loop (`WakeMainLoop`). The program's `onActivity` is the caller's.
- **Output handler.** What the screen must send back (keys, replies) is `PtyProcess::Write`, called during `Update` and the typing calls.
- **States.** `Start` makes a new screen and view every time (a restart is `Start` again; the old program is hung up first). A program that ended is `Exited{code}`: the PTY is released, the screen keeps its last picture, typing is ignored. A failed start is `Failed{message}` with the same picture rules. Before any start everything is a no-op.
- **Scroll** is an offset in lines kept as an offset, not a place in the text: output while scrolled up leaves it alone; any typing returns to the live screen. `TERM=xterm-256color` and `COLORTERM=truecolor` are added unless the caller names them.
- **Resize** acts only when the size differs, on the screen and the PTY (SIGWINCH).

## TerminalSlots and TerminalKeyMap

- **A session is given, not owned.** The model hands the slot the active tab's session (`SetSession`; null draws nothing and takes no keys), every frame it changes, and asks the focus once for the new one. The session must outlive its time in the slot: a tab that closes is replaced in the slot first. The grid is resized to the slot's region for whichever session it holds.
- **Drawing.** The cell is the advance of `M` by the text line height of the mono font (`ScopedMonoFont`); a run is a background rectangle, its text at `col` times the cell width (rounded down to a pixel, so neighbours meet), then underline and strike. Bold is the same face in a brighter colour; italic and blink are not drawn. The cursor is a block at partial alpha while focused, an outline when not. The slot calls `TerminalSession::Resize` with the child's grid every frame (a size the session has is ignored), so a restarted session is brought to the region at once.
- **The focus** is the child window's: an `InvisibleButton` under the picture takes the click (a drag moves nothing), and ImGui's own rule gives it back on a click elsewhere. A panel that is focused but not clicked in has no keyboard.
- **The keyboard** is owned while focused: every key from Tab to Oem102 is claimed (`SetKeyOwner`) **each frame**, because `DispatchEditorHotkeys` runs before the panels draw and sees the claim of the frame before; owner-aware readers (`Shortcut` with `RouteGlobal`, ImGui's navigation, Escape) then skip them. `SetNextFrameWantCaptureKeyboard(true)` keeps the keys from the game, and `PlatformImeData.WantTextInput` starts SDL's text input (no characters arrive without it) and makes `io.WantTextInput` true next frame, which the other panels already respect. Escape and Tab are the program's. The slot reads its keys with its own owner id, or its claim would hide them from it.
- **Keys and text.** Characters come from `io.InputQueueCharacters` (control characters dropped); keys of `MapTerminalKey` come from `IsKeyPressed` with repeat: the named keys, Ctrl + letter, Alt + letter, digit or Space. A frame that sent a Ctrl or Alt stroke drops its characters (Option + a types another letter on macOS). Ctrl + I, J and M are unmapped: libvterm sends them as CSI u. Ctrl + C is 0x03, never a copy.
- **Modifiers** are the trap: with `ConfigMacOSXBehaviors` ImGui swaps the two keys, so `io.KeyCtrl` is Cmd and `io.KeySuper` the Control key. The program's Control is `KeySuper` there and `KeyCtrl` elsewhere (`GetTerminalModifiers`); the other of the two (`HoldsTerminalCommandKey`) is the system's, and a press with it held is not sent. Paste is Cmd + V on macOS and Ctrl + Shift + V elsewhere.
- **The wheel** over the slot scrolls the scrollback three lines a notch with the remainder kept for a trackpad; the alternate screen has no scrollback, so a full-screen program gets no wheel (mouse reporting is not done).

## The panel

`config/panels/TerminalPanel.xml` (window `Terminal###Terminal`, docked, hidden at start, command `view.terminal`, View menu item "Terminal", palette) over `TerminalPanelModel` (source `terminal`, view `TerminalPanelView`) and the slot. Not in any ready workspace (`GetWorkspacePanels` has its row, so a saved layout keeps its flag); `Policy::Hidden` on a phone, which has neither a keyboard nor a PTY. On a platform without PTYs (`PtyProcess::IsAvailable`) the asset shows an empty state and nothing starts.

- **Start.** The first open with no tab (`OnOpenChanged(true)`) adds a Shell, never at the editor's start and never the remembered agent (an agent CLI must not start unasked): `$SHELL -l` (`/bin/zsh` without it; login, because an editor started from the Finder has a minimal `PATH`), in the project folder (the user's home without one). Every open, and every change of the active tab, gives the slot the focus once (`TerminalSlots::RequestFocus`), so typing needs no click. The model reads `terminal.json` at `Initialize` (the user folder's; `SetSettingsFile` is the seam) for the last choice.
- **Lifetime.** The tabs belong to the model, and a mode switch destroys the panels, so every program ends there (and every token is revoked) and a new Shell starts at the next open. While the panel is closed `Update` does not run: the programs stay, their output waits in the PTY's bounded buffer, and an end is seen at the next open.
- **MCP environment.** `TerminalTabs` gives each program `BAGI_MCP_URL` and `BAGI_MCP_TOKEN` of a client `terminal-<n>` of its own (`AgentChatRunner::IssueTerminalEnvironment()`, none while the MCP server is off), so `claude` or `opencode` started in it reads the project's `.mcp.json` (`FileSystem/CLAUDE.md`, "Agent files"). The token lives in the program's environment only and is revoked with the program or the tab ("TerminalTabs"). A start with the server off still starts the program and the view says `mcpOff`; the terminal never starts the server (the owner's switch, Start MCP in the Chat panel).
- **The view mirrors the active tab:** `exited`, `failed`, `statusText`, `canRestart` and `mcpOff`; the window title stays `Terminal`.
- **Restart.** `terminal.restart` (not rebindable, no chord, only while the panel is open) hangs the active tab's program up and starts it again with a new token. The button shows when the program exited, did not start, or has no MCP variables (a restart gets them once the server is on).
- **Test seams.** `SetProgram`, `SetEnvironmentSource`, `SetRevokeSink` and `SetSettingsFile`; `TerminalPanelAssetTest` draws the shipped file over the model and the slot in an ImGui context with no backend.

## PtyProcess

- **Why not `ChildProcess`** (`BECore/Utils`): that is two pipes and no standard input; a PTY gives the program a controlling terminal of its own (its own session) and a window size.
- **Threading.** One thread (`Thread`, the lock `Pty process`, `Threading/CLAUDE.md`) `poll`s the master and a self-pipe; the main thread never waits for it. Output is read into a buffer bounded by `kPtyMaxBufferedOutputBytes`: when full the thread stops reading, the program blocks on its full terminal, and the next `Drain` that frees room wakes the thread. `Write` queues into a bounded buffer and refuses when it is full; the thread writes it on `POLLOUT`. `Drain` copies at most `maxBytes` out under the lock and calls the consumer without it. `onActivity` runs on the thread of the object.
- **Exit.** The thread reaps with `waitpid(WNOHANG)` on a short tick (a hang-up of the master is not reliable: a grandchild may keep the terminal open after the program ended), reads what is left, and only then sets the code. `GetExitCode` answers only once `Drain` has handed over the last byte, so a consumer that drains and then asks never loses the end of the output.
- **After the fork.** The child of a threaded process may call only async-signal-safe functions, so everything is made before the fork (the argument and environment arrays, the program path, the descriptors to close) and the child only calls `chdir`, `sigaction`, `close`, `execve` and `_exit(127)`. Signals are blocked in the parent thread across the fork, and the child resets the handlers and ignored signals it copied (`SIGPIPE` is ignored by SDL) before it unblocks them, so an early hang-up kills the child by its default action. `TERM` and `COLORTERM` are the caller's `environment`, not set here.
- **Shutdown order.** The destructor sets the end request and wakes the thread: `SIGHUP` (then `SIGCONT`) to the program, its group and the terminal's foreground group (a shell puts jobs in groups of their own), `SIGKILL` after `killGraceMs`; the thread reaps and ends, `join`, then the descriptors close. It never waits longer than the grace; a job in a background group is left to the shell's hang-up handling and the kernel's at the close of the master.
- **Platforms.** The real body is under `SDL_PLATFORM_APPLE || SDL_PLATFORM_LINUX` (`forkpty`: `<util.h>`, `<pty.h>` with `-lutil`); elsewhere `Start` is the error "no terminal on this platform".
