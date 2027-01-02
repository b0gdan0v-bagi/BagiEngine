# An app's own editor is offered its updates, and --chat keeps its editor settings

- Version: 1.129.1
- Entry: app-editor-release-gaps
- Date: 2027-01-02
- Bump: patch

## Changed
- The update check of an app's editor compares the offered version with the version the app shows, not with the engine's.
- The build number of an app's editor counts the commits of the engine and those of the app's own repository, so a release that changes only the app is offered too. Commit the change before making the package, or the number does not move.
- `package_app.py --chat` keeps the other attributes of the app's `EditorConfig.xml` (`startDocument`, `layoutFolder`) and changes only the workspace.
