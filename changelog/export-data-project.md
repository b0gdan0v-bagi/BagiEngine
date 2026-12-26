# Export: a project of data becomes a Mac app without a C++ wrapper

- Version: 1.49.0
- Entry: export-data-project
- Date: 2026-12-26
- Bump: minor

## Added
- `export.py build --project <folder> --app --play` makes a macOS app out of a data-only project, with the name, the start scene and the icon of the project.
- The downloaded Mac editor has Export: it makes the app and its zip from the open project, with no compiler and no Python. The app is signed ad hoc, and a project with shader sources of its own is refused.
- `ToolRunLimits::cancel` ends a running tool from another thread.
- `FindManifestRoot` finds the content root that holds a project's manifest.

## Changed
- A packaged player takes its name and start scene from the `project.xml` of its content.
- With a project open the Export window offers only what applies to a project.
