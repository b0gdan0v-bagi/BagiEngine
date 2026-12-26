# Export: a project of data becomes a web page without a C++ wrapper

- Version: 1.53.0
- Entry: export-data-project-web
- Date: 2026-12-26
- Bump: minor

## Added
- `export.py build --project <folder> --platform web` makes a web page out of a data-only project, with its name, and the colours and the icon of its `web/app.json`.
- The downloaded Mac editor exports the open project as a web page too, with no compiler and no Python, and Run serves the page to this machine. A project with shader sources of its own is refused.
- `PageServer` serves the files of a folder to browsers of this machine.
- `Sha256Hasher` hashes data that comes in parts.
