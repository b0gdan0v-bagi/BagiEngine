# Windows: projects in folders with non-ASCII names open

- Version: 1.90.4
- Entry: windows-utf8-args
- Date: 2026-12-28
- Bump: patch

## Changed
- Windows: a program built by `be_add_app` gets its command line as UTF-8, whatever the system's code page. A project, a content overlay or an install folder with Cyrillic or other non-ASCII letters works; before, the editor closed without a message. A tool with a `main` of its own still has to convert its arguments.
