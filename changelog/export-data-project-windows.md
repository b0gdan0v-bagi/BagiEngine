# Export: a project of data becomes a Windows app without a C++ wrapper, on a Windows PC

- Version: 1.56.0
- Entry: export-data-project-windows
- Date: 2026-12-26
- Bump: minor

## Added
- On Windows, `export.py build --project <folder> --app --play` makes a folder and a zip with the app of a data-only project. The executable carries the project's name, the engine's version and the icon `windows/AppIcon.ico` of the project.
- The export says what SmartScreen tells a person who opens an unsigned program.
