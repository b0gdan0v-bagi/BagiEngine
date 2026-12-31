# Terminal and chat windows

A real program (a shell, or an agent of the list) in a pseudo-terminal, drawn in a dock window of its own, one per chat. **Editor only**: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`), so an app build carries neither the PTY nor libvterm (`external/libvterm`, `THIRD_PARTY_NOTICES.md`; the target `libvterm` is linked `PRIVATE` into `RuntimeModule`, and no engine header includes `vterm.h`, so the tests need no include path).

Each layer is tested alone, and only the slot (`TerminalSlots`), the chat window and the widget use ImGui: the PTY (`PtyProcess`, no libvterm), the screen over libvterm, the view (cells as runs), the session that joins the three, the chat list (`TerminalChats`: a session and an MCP client per chat) and the models do not. What each class does is in its header.

## Launchers and `terminal.json`

- **A start line comes from the agent list** (`McpConnect/CLAUDE.md`, "Agent list"). **The token is on no command line:** Claude's entry gives `bagi-editor` to `--mcp-config` as `${BAGI_MCP_URL}` / `${BAGI_MCP_TOKEN}`, which claude expands itself, and turns off the project's `.mcp.json` copy.
- **OpenCode gets `--standalone`** by an `ifHelp` condition, where its `--help` lists it. Without it OpenCode 2 talks to a shared background service, which expands the `{env:BAGI_MCP_*}` of the project's `opencode.json` from its own environment, so `bagi-editor` never connects; a private server gets the chat's. The probe runs in the chat's shell, off the main thread.
- **Codex gets the server by `-c` overrides** that name the token's variable, and the hint as `developer_instructions`, which replaces the person's own for that chat. An override also keeps it off its shared server, which would not see the chat's variables (read in the 0.180.0 source, never run), and `--no-daemon` says so where the flag exists.
- **The agent hints** (`TerminalLaunchers.h`; which one a chat gets: `ChooseTerminalAgentHint`) are ASCII with no `'`, and the content and no-project ones have no `"` or `\` either: `tools/control/eval/eval_agent.py` reads the content text from the header. The no-project one names the plain editor's page (`kPlainEditorPageUrl`, `EditorHost.h`), where an app of one's own is made.
- **Availability** is `FindTerminalProgram`, so a program the login profile's `PATH` lacks fails inside the window with the shell's own message.
- **Windows** has no login profile to set `PATH`, so an agent is started without a shell (`MakeWindowsLauncherArguments`). An `.exe` anywhere on `PATH` wins over a `.cmd`, since its arguments meet no `cmd.exe` rules. A batch file (an npm install) and an agent with `ifHelp`, for the probe, go through `cmd.exe` with `verbatimArguments`. Every agent's start line also sets `NoDefaultCurrentDirectoryInExePath`: a shim or the agent itself starts `node` and its like by a bare name, and the chat's folder may be a project from somebody else. The Shell keeps the person's search.
- **`cmd.exe` reads a line before the program does:** it expands `%` and `!` even inside quotes, and a quote of the text turns its quoting off, so an argument it would read otherwise is refused, never escaped. Hence a hint has no `%`, `!` or `"`. Programs are named by full path: `cmd.exe` looks in the chat's folder first.
- **`terminal.json`** (the editor's user folder, `widgets-module.md`, "Per-user files") holds `launcher` (the last pick of the New chat dialog), `chats` (a list of `{id, kind, title, slot}`, what `TerminalChats::Restore` takes) and `nextChatId`. `launcher` and `kind` are `shell` or an agent's key, and one the list lacks is kept: such a chat comes back and its `Begin` says why. A bad or wrong-typed value is the default, a chat entry of the wrong type is dropped alone, a title is cleaned and cut; an unknown key is kept and written back, a file that does not parse is moved aside by the first write, loading never writes it.
- **Two editors** (`TerminalChatStore`). `slot` says which running editor has a chat: each holds `terminal-chats.<slot>.lock` for its life, so another neither brings that chat back nor drops it, and the chats of an ended editor come back in the next one that starts. A write takes `terminal.json.lock` and replaces only the entries of the slots its editor holds, never the file from a state read earlier. An id is unique in one editor only, so a restore renumbers a repeated one.
- **Not readable now** (`EditorLayout/UserFile.h`): no write, and `TerminalChatsHost` tries again. A store whose `Open` could not read keeps the chats of its slots in the file and does not bring them back mid-run, where their windows would meet this run's chats and ids. Chats of its slots past `kMaxTerminalChats` are kept the same way.

## Chats and tokens

- **The gate.** A chat's program never starts without the MCP server. `Add` makes a chat that has not begun and `Begin` is the only start; a running program is never ended because the server is off, and a restart revokes the old token only after the new environment is in hand. A restored chat is not begun, and nothing begins it unasked.
- **Environment.** A chat's program does not inherit an outer IDE's variables (`kOuterIdeVariables`): with them claude attaches to that IDE and reads the file open there.
- **Revoked once.** A client `terminal-<n>` is revoked (`RevokeMcpTerminalClient`, which refuses any other prefix, only on the server that issued it) when its chat closes or begins again, its program did not start or ended (seen in `Update`, also for a chat nobody looks at), and at the host's end ("The widget"). The chat's view has the name and `serverGeneration` of the server that issued it, never the token: the token is in the session's environment only.
- **A chat is not renamed**, and its id is never reused, across runs too. The cap (`kMaxTerminalChats`) is there because the server's tokens are limited and an evicted one cuts a live chat off without a word.
- **Close is a request**, settled by `TerminalChats::Update`: a draw may still hold the session.
- **Nobody waits for a hung-up program.** It may handle or ignore the hang-up and end only after the kill grace, so a close and a restart move its `PtyProcess` to a list that `Update` drains and drops, and the list's end hangs every program up before it waits for any.

## Revert

`FindRevertableSteps` counts the newest applied steps authored by the chat's client and stops at anyone else's. **A step is not always one author's:** while the agent's edit group is open, a person's scene edits join it, and the group keeps the agent's name, so Revert takes them with it. The group commits after `McpServer::kGroupIdleCommit` without a call, and Revert does nothing while it is open. The reverted steps stay in redo (`TerminalRevert.h` has the other refusals). A step kept on a card (`src/Widgets/Feedback/CLAUDE.md`, "Agent changes") ends the run too.

## The chat window

- **One model per window.** A window has its own `TerminalChatModel` (`config/panels/TerminalChatPanel.xml`, source `chat`), `PanelDataSources`, `PanelSlots` and interpreter. It runs a clicked command on its own model (`closeConfirm` / `closeCancel` answer only its own pending close) and emits `EditorCommandEvent` only for one it does not own.
- **The MCP notice is derived each frame**, never stored (the cases: `TerminalChatModel.h`). Revert's flag is asked every frame too: the history has no signal.
- **The paste buttons** (node path, asset path, editor context) paste with `TerminalSession::Paste`, bracketed only after the program asked for it and never with an Enter, so the person reads the text there first. What they paste, and the Start agent paste, is data: `CleanPastedText` leaves no control character in it, since a program that did not ask for bracketed paste runs a line at each break (the person's own clipboard keeps its line breaks). The context is read only on a click and capped, since it is read in the program.
- **The cards** of what agents changed stand above the screen of every window, the slot `agentChanges` (`src/Widgets/Feedback/CLAUDE.md`, "Agent changes"). The terminal is another program, so a card is never among its messages.
- **File** emits `TodoNewEntryRequestEvent` (title and program label) when a Todo panel exists, else a toast: a chat never creates or opens the Todo panel.
- **The asset** has no `command` and is listed in no `WidgetsConfig.xml`: the window makes its name, `<title>[ (ended)| (failed)]###chat<id>`, again only when the title or phase changes.

## What goes with a message

An agent's chat (not the Shell) has a line above the screen naming the node selected in the Scene Editor or the file selected in Files, whichever was chosen last, with a button that takes it off until another is chosen. The path is pasted into the program right before the Enter of a typed message (`AgentAttachment`, fed by the slot).

- **Into the program's input, before its Enter**, because the program is another one: there is no other way into its message.
- **The input box cannot be read**, so the message is inferred from the keys, and whatever is in doubt sends nothing (the cases: `AgentAttachment.h`). A wrong paste acts in the program: it answers a menu, or becomes a command's argument.
- **The line is there while the program runs, with or without something to send:** a row that came and went with the selection would resize the terminal at every click, and a program redraws on a resize.
- The path is data: it is cleaned of control characters, so a node's name cannot press Enter or end the paste.

## The widget

- `TerminalChatsWidget` (in no `EditorPanelRegistry`) owns a window per chat. A window whose chat closed is erased in `Update`, never inside a draw. Inert without PTYs and in a browser.
- **`TerminalChatsHost` owns the chats**, the remembered launcher and `terminal.json` (written when `GetVersion()` moved), because they must outlive the widget: a switch of the run mode destroys the windows and the next widget shows the same chats. **The widget's destructor ends nothing.** While no widget is there the host updates the chats from `RenderEvents::NewFrameEvent`, so a program does not block on a full PTY and its terminal queries are answered. `Application::Cleanup` destroys the host, after the widgets: that ends every program and revokes every token, and writes only what a refused write left.
- What a window's model keeps and is not the conversation is lost with the widget: a begin still waiting for the server, a Start agent paste still waiting for a quiet screen, the last selected asset, the keyboard focus.
- **The chat column** is there while the widget is active (it is a source of `EditorChatWindows`), and without it while a change of an agent is pending. A hidden column draws no window, and `TerminalChats::Update` and the models go on; a chat that is made shows it (`EditorLayout/PanelShell/CLAUDE.md`, "The chat column").
- Nothing is drawn in the Phone layout. Each window holds an `EditorChatWindowHandle` (`EditorLayout/EditorChatWindows.h`), so `PanelDock` docks it into the chat column by that id (`EditorLayout/PanelShell/CLAUDE.md`, "The dock shell"); the registration ends with the window.
- **Starts.** The "New chat" dialog (`config/panels/NewChatPanel.xml`) and the Todo card's Start agent only ask with an event; the widget makes the chat, and its window begins at once if the server listens. Start agent takes the remembered launcher and pastes the entry id once the program's screen shows text and is quiet (an agent draws its input box late, and a pseudo-console's setup or a resize changes a screen with nothing on it), with no Enter.

## Screen, view, session

- **Program output is untrusted.** The library is patched where it wrote or read out of bounds or looped (`external/libvterm/CMakeLists.txt` lists the fixes), `Write` hands it no empty write, and the title is bounded (`kTerminalTitleBytes`).
- **UTF-8 split by a write.** libvterm decodes a character cut by the end of a write wrongly when the run began with ASCII, so `TerminalScreen::Write` holds back the cut tail and feeds it with the next write.
- **Cells.** One code point per cell; the right half of a wide character is a cell of width 0.
- **Reverse video is applied by the view**, not the screen: a default colour stays symbolic because the view does not know the palette.
- **The frame budget** (`kTerminalFrameOutputBytes`) keeps a flood (`yes`) from holding the frame: the rest waits in the PTY's buffer and a leftover wakes the main loop.
- **Scroll** is an offset in lines, not a place in the text: output while scrolled up leaves it alone; any typing returns to the live screen.

## Keyboard, focus and drawing

- **A session is given, not owned:** the slot is handed another one, or null, before a chat closes. Each window registers its slot in its own `PanelSlots`, and the grid is resized to the slot's region for whichever session it holds.
- **The focus** is the child window's: an `InvisibleButton` under the picture takes the click (a drag moves nothing). A panel that is focused but not clicked in has no keyboard.
- **The keyboard** is claimed key by key **each frame** while focused, because `DispatchEditorHotkeys` runs before the panels draw and sees the claim of the frame before. It is also kept from the app. Escape and Tab are the program's.
- **Keys and text.** Characters come from `io.InputQueueCharacters`, named keys and strokes from `MapTerminalKey`. A frame that sent a Ctrl or Alt stroke drops its characters (Option + a types another letter on macOS). A Ctrl chord sends the byte of a legacy terminal where there is one (a shell reads nothing else), and libvterm's CSI u where there is none.
- **Modifiers** are the trap: with `ConfigMacOSXBehaviors` ImGui swaps the two keys, so `io.KeyCtrl` is Cmd and `io.KeySuper` the Control key. The program's Control is `KeySuper` there and `KeyCtrl` elsewhere (`GetTerminalModifiers`); a press with the other held is the system's.
- **The mouse** is the program's only when it asked for it (modes 1000, 1002, 1003; libvterm picks the encoding); otherwise the wheel scrolls the scrollback, which the alternate screen does not have. While the view is scrolled back nothing is reported: the cells on screen are not the ones the program has there. A terminal reset (RIS, `reset`) clears libvterm's mouse flags without a callback, so the kept mode goes stale and whether bytes went out is what counts.
- Bold is a brighter colour; italic and blink are not drawn.

On Windows the console stands between: it parses what is written back into key presses, and a program reads either those (PowerShell, `cmd`) or VT sequences the console makes of them (the agents). The terminal cannot see which.

- **Named to the console.** It drops CSI u and looks a character up in the keyboard layout (with a Russian one ESC `x` is no Alt + X), so those strokes go as its own input sequence (`EncodeTerminalStroke`). Once it has read one, it holds a lone ESC and ESC DEL for the start of another, hence Escape and Alt + Backspace go that way for every program.
- **Which program.** One that asked for bracketed paste reads VT sequences (the shells do not ask): it gets CSI u as written, since the console would turn a named Shift + Enter into CR, which submits an agent's message.
- **What it cannot say.** Ctrl + Escape and Alt + Escape are the system's and arrive as a plain Escape. A program that reads VT sequences and did not ask for bracketed paste gets the console's legacy byte for a named stroke.
- **Paste and mouse** pass as they are: the console hands a program's request for bracketed paste and the mouse modes to the terminal, asks for the mouse itself for a program that reads mouse records, and takes the paste markers out for one that reads keys.
- **AltGr** is Ctrl + Alt to ImGui: a frame with both and typed characters sends the characters alone.

## PtyProcess

- **Why not `ChildProcess`** (`BECore/Utils`): that is two pipes and no standard input; a PTY gives the program a controlling terminal and a window size.
- **The main thread never waits:** one thread per process reads and writes the master, and the output buffer is bounded, so a program nobody drains blocks. The thread writes to the master outside the lock, from a copy, so `Write` does not wait for the terminal.
- **The input bound** holds what the terminal has not taken, not what the program has not read: in line mode the terminal drops unread input past its line limit instead of pushing back, so a test of the bound puts the terminal in non-canonical mode first.
- **Exit.** The thread polls `waitpid(WNOHANG)`, because a grandchild may keep the terminal open after the program has ended.
- **After the fork.** The child of a threaded process may call only async-signal-safe functions, so everything is made before the fork and the child only calls `chdir`, `sigaction`, `close`, `execve` and `_exit(127)`; signals are blocked across the fork and the child resets the handlers it copied (SDL ignores `SIGPIPE`). `TERM` and `COLORTERM` are the caller's `environment`.
- **Platforms.** `Start` works on macOS and Linux (`forkpty`) and on Windows (ConPTY, `PtyProcessWindows.cpp`; Windows 10 1809 is the floor of an editor build); elsewhere it is an error. `IsAvailable()`, which turns the chats on, is true on those three.

On Windows the contract is the same, by other means:

- **Pipes.** The console takes plain handles and the thread must wait on reads, writes and the program at once, so they are named pipes with only this process's end overlapped.
- **No standard handles for the program** (`STARTF_USESTDHANDLES`, all null): redirected ones of this process (a test runner) would take its output past the console.
- **The end.** The output pipe outlives the program: the thread waits for the process, lets the output settle, since the console draws a moment after the write, and closes the console. `ClosePseudoConsole` runs on a thread of its own: before Windows 11 24H2 it waits for the output to be read.
- **One thread owns the console handle**, so `Resize` only leaves the size for it.
- **The job** ends what the program started only when the end was asked: a program with a window started from the shell survives `exit`. It has no kill-on-close for that reason.
- **The bytes are the console's, not the program's:** it draws the text anew with its own cursor moves and title, so a test cannot count them.
- **The console reads input whether the program does or not**, so the input bound holds only what it has not taken.
- **Ctrl+C.** A process may have inherited "ignore Ctrl+C" from what launched it, and hands it on, so it is cleared while the program is made, and set back: a Ctrl+C sent to a shared console (Python's `os.kill(pid, 0)` sends one) ends every process there that does not ignore it.
- **No batch file by name:** `cmd.exe` would read the quoted arguments by its own rules; who needs one makes the line of `cmd.exe` itself.
- **Tests** run `tests/PtyProbe/`, a plain Win32 program that reports what the system gave it; the layers above run scripts in the shell Git brings (`tests/Common/TestShell.h`) and are skipped without it.
