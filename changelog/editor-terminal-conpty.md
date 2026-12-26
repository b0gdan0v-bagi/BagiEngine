# Editor on Windows: the terminal and the agent chats

- Version: 1.70.0
- Entry: editor-terminal-conpty
- Date: 2026-12-26
- Bump: minor

## Added
- The editor's chats run on Windows, through a pseudo console (ConPTY): Shell (`pwsh`, else Windows PowerShell, else `cmd.exe`), Claude, OpenCode and Gemini, with the **Agent** column and the change cards above a chat. An agent installed as a `.cmd` of npm starts too; an `.exe` is preferred.

## Changed
- The editor on Windows needs Windows 10 version 1809 or newer (it was 1803): the terminal links `CreatePseudoConsole`. Builds without the editor are not touched.
