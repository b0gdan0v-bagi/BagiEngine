# Terminal panel

A real program (a shell, then `claude` or `opencode` inside it) in a pseudo-terminal, drawn in an editor panel. **Editor only**: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`), so a game build carries neither the PTY nor libvterm (`external/libvterm`, `THIRD_PARTY_NOTICES.md`; the target `libvterm` is linked `PRIVATE` into `RuntimeModule`, and no engine header includes `vterm.h`, so the tests need no include path).

## Layers, each tested alone, none but the slot with ImGui

| File | Role |
|------|------|
| `TerminalScreen.{h,cpp}` | libvterm behind a pimpl: bytes in, cells, cursor, title, scrollback and revisions out, keys and paste in as the bytes a program expects |
| `PtyProcess.{h,cpp}` | a program in a pseudo-terminal on a thread of its own: bytes in and out, window size, exit code; no libvterm, no ImGui |
| `TerminalView.{h,cpp}` | the cells as runs per row, rebuilt for the rows that changed only; no ImGui |
| `TerminalSession.{h,cpp}` | the three together: start, per-frame `Update`, resize, typing, scroll, the state (`NotStarted`, `Running`, `Exited{code}`, `Failed{message}`); no ImGui |

(The slot and the panel are added by the later steps of the entry; extend this table as they land.)

## TerminalScreen

- **Threads.** libvterm is not thread safe and every call goes through the main thread only; a PTY thread never touches the screen (it queues bytes, the main thread feeds `Write`).
- **Cells.** One code point per cell: a combining mark is dropped. The right half of a wide character is a cell of width 0 that draws nothing. A colour is RGB or "default"; indexed colours are resolved through libvterm's palette and reverse video is left to the view (the cell only says `kTerminalAttrReverse`).
- **Revisions** come from one clock, so a number is never reused: a row's, the screen's and the scrollback's all move forward. A view that remembers the number it saw knows its row is the same iff the number is. The damage is merged to whole rows (`VTERM_DAMAGE_ROW`) and flushed at the end of each `Write`; a scroll bumps the rows it moved and a resize every row.
- **Scrollback** is a ring allocated at the constructor (`scrollbackLines` lines, each reserved for the starting width), so a steady `Write` allocates nothing; a line pushed into a full ring drops the oldest; when the screen grows taller libvterm pops lines back. The alternate screen (`ESC[?1049h`) never touches it. A line keeps the width the screen had when it was pushed and loses what `TerminalCell` cannot say (curly underline, conceal, font).
- **UTF-8 split by a write.** libvterm decodes a character cut by the end of a write wrongly when the run began with ASCII (the state of the cut sequence is kept in two places), so `Write` holds back the cut tail (at most 3 bytes) and feeds it with the next write.
- **Output.** What the program must receive (keys, replies such as the cursor report `ESC[6n`) goes to the handler during the call that caused it; with no handler it is dropped.
- **Keys.** `SendText(utf8, modifiers)` is typed text: Ctrl + `c` is 0x03, Alt + `x` is ESC `x`. `SendKey` is a `TerminalKey`; what the program gets for an arrow depends on its modes (application cursor keys, `ESC[?1h`), which libvterm tracks.
- **Paste** is bracketed (`ESC[200~ ... ESC[201~`) only after the program asked (`ESC[?2004h`). The payload does not go through libvterm's key path (a line break would become what Enter sends): line breaks become CR, and every control character other than tab (DEL included) is dropped, so the text can neither end its own bracket (ESC) nor run as keys.

## TerminalView

- **Rebuild rule.** A visible row is rebuilt only when its source (a screen row, or which scrollback line after the offset moved), its revision (the row's, or the scrollback's for a scrolled-up row), the screen object or the screen size differ from the last `Update`. A steady `Update` rebuilds nothing and allocates nothing (the row vectors and text keep their capacity); a scroll by a line changes the source of every row, so it rebuilds them all.
- **Runs.** Adjacent cells with the same colours and attributes are one `TerminalRun` (`col`, `cellCount`, a slice of the row's UTF-8 text); a wide character counts two cells and its right half adds nothing. A blank cell with the default background and no underline or strike makes no run, so a space between two words splits them; the text of a run starts at `col` times the cell width either way.
- **Reverse is applied here.** The paints are `TerminalPaint`: an RGB value or a symbolic default (`DefaultForeground`, `DefaultBackground`), because the view does not know the palette and reversed default text is drawn in the background colour; the run's attributes never carry reverse.
- **Scroll offset** is the caller's (the session's), clamped by `Update` to the scrollback and 0 on the alternate screen; `GetScrollOffset` is the value used. The cursor shows only at offset 0 and when the program shows it.

## TerminalSession

- **Update** drains at most `kTerminalFrameOutputBytes` into the screen, then asks `GetExitCode` and brings the view up to date. The budget keeps a flood (`yes`, a large `cat`) from holding the frame: the rest waits in the PTY's bounded buffer, the program blocks on its full terminal meanwhile, and a leftover wakes the main loop (`WakeMainLoop`) since the PTY thread has nothing new to report about it. The program's `onActivity` is the caller's.
- **Output handler.** What the screen must send back (keys, replies) is `PtyProcess::Write`, called during `Update` and the typing calls.
- **States.** `Start` makes a new screen and view every time (a restart is `Start` again; the old program is hung up first). A program that ended is `Exited{code}`: the PTY is released, the screen keeps its last picture, typing is ignored. A failed start is `Failed{message}` with the same picture rules. Before any start everything is a no-op.
- **Scroll** is an offset in lines owned here and kept as an offset, not as a place in the text: output while scrolled up leaves the offset alone. Any typing returns to the live screen. `TERM=xterm-256color` and `COLORTERM=truecolor` are added unless the caller names them.
- **Resize** acts only when the size differs, on the screen and the PTY (SIGWINCH).

## PtyProcess

- **Why not `ChildProcess`** (`BECore/Utils`): that is two pipes and no standard input; a PTY gives the program a controlling terminal of its own (its own session) and a window size.
- **Threading.** One thread (`Thread`, the lock `Pty process`, `Threading/CLAUDE.md`) `poll`s the master and a self-pipe; the main thread never waits for it. Output is read into a buffer bounded by `kPtyMaxBufferedOutputBytes`: when full the thread stops reading, the program blocks on its full terminal, and the next `Drain` that frees room wakes the thread. `Write` queues into a bounded buffer and refuses when it is full; the thread writes it on `POLLOUT`. `Drain` copies at most `maxBytes` out under the lock and calls the consumer without it. `onActivity` runs on the thread of the object.
- **Exit.** The thread reaps with `waitpid(WNOHANG)` on a short tick (a hang-up of the master is not reliable: a grandchild may keep the terminal open after the program ended), reads what is left, and only then sets the code. `GetExitCode` answers only once `Drain` has handed over the last byte, so a consumer that drains and then asks never loses the end of the output.
- **After the fork.** The child of a threaded process may call only async-signal-safe functions, so everything is made before the fork (argument and environment arrays, the absolute program path, the list of descriptors without close-on-exec) and the child only calls `chdir`, `sigaction`, `close`, `execve` and `_exit(127)`. Signals are blocked in the parent thread across the fork, and the child resets the handlers and ignored signals it copied (`SIGPIPE` is ignored by SDL) before it unblocks them, so an early hang-up kills the child by its default action. `TERM` and `COLORTERM` are the caller's `environment`, not set here.
- **Shutdown order.** The destructor sets the end request and wakes the thread: `SIGHUP` (then `SIGCONT`) to the program, its group and the terminal's foreground group (a shell puts jobs in groups of their own), `SIGKILL` after `killGraceMs`; the thread reaps and ends, `join`, then the descriptors close. It never waits longer than the grace. A job of the shell in a group that is not the foreground one is left to the shell's own hang-up handling and the kernel's hang-up at the close of the master.
- **Platforms.** The real body is under `SDL_PLATFORM_APPLE || SDL_PLATFORM_LINUX` (`forkpty`: `<util.h>`, `<pty.h>` with `-lutil`); elsewhere `Start` is the error "no terminal on this platform". The Linux branch is unbuilt here.
