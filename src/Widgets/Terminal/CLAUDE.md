# Terminal panel

A real program (a shell, then `claude` or `opencode` inside it) in a pseudo-terminal, drawn in an editor panel. **Editor only**: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`), so a game build carries neither the PTY nor libvterm (`external/libvterm`, `THIRD_PARTY_NOTICES.md`; the target `libvterm` is linked `PRIVATE` into `RuntimeModule`, and no engine header includes `vterm.h`, so the tests need no include path).

## Layers, each tested alone, none but the slot with ImGui

| File | Role |
|------|------|
| `TerminalScreen.{h,cpp}` | libvterm behind a pimpl: bytes in, cells, cursor, title, scrollback and revisions out, keys and paste in as the bytes a program expects |

(The PTY, the view, the session, the slot and the panel are added by the later steps of the entry; extend this table as they land.)

## TerminalScreen

- **Threads.** libvterm is not thread safe and every call goes through the main thread only; a PTY thread never touches the screen (it queues bytes, the main thread feeds `Write`).
- **Cells.** One code point per cell: a combining mark is dropped. The right half of a wide character is a cell of width 0 that draws nothing. A colour is RGB or "default"; indexed colours are resolved through libvterm's palette and reverse video is left to the view (the cell only says `kTerminalAttrReverse`).
- **Revisions** come from one clock, so a number is never reused: a row's, the screen's and the scrollback's all move forward. A view that remembers the number it saw knows its row is the same iff the number is. The damage is merged to whole rows (`VTERM_DAMAGE_ROW`) and flushed at the end of each `Write`; a scroll bumps the rows it moved and a resize every row.
- **Scrollback** is a ring allocated at the constructor (`scrollbackLines` lines, each reserved for the starting width), so a steady `Write` allocates nothing; a line pushed into a full ring drops the oldest; when the screen grows taller libvterm pops lines back. The alternate screen (`ESC[?1049h`) never touches it. A line keeps the width the screen had when it was pushed and loses what `TerminalCell` cannot say (curly underline, conceal, font).
- **UTF-8 split by a write.** libvterm decodes a character cut by the end of a write wrongly when the run began with ASCII (the state of the cut sequence is kept in two places), so `Write` holds back the cut tail (at most 3 bytes) and feeds it with the next write.
- **Output.** What the program must receive (keys, replies such as the cursor report `ESC[6n`) goes to the handler during the call that caused it; with no handler it is dropped.
- **Keys.** `SendText(utf8, modifiers)` is typed text: Ctrl + `c` is 0x03, Alt + `x` is ESC `x`. `SendKey` is a `TerminalKey`; what the program gets for an arrow depends on its modes (application cursor keys, `ESC[?1h`), which libvterm tracks.
- **Paste** is bracketed (`ESC[200~ ... ESC[201~`) only after the program asked (`ESC[?2004h`). The payload does not go through libvterm's key path (a line break would become what Enter sends): line breaks become CR, and every control character other than tab (DEL included) is dropped, so the text can neither end its own bracket (ESC) nor run as keys.
