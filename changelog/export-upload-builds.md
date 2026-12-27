# Export: a package made in the editor cannot be sent to the owner's builds, and each platform is exported by hand, one at a time

- Version: 1.77.0
- Entry: export-upload-builds
- Date: 2026-12-26
- Bump: minor

## Added
- The Export window makes several targets in one run: check boxes for the Mac app, the web page and Android, made one after another, with a row per result; one that fails does not stop the others.
- **Upload to builds**: an option of a run and a button on a result, through the program `bagi-ci` where the computer has it. A package made before the project's last save is sent only after a warning. An agent has the same through the job `export`. Not offered without `bagi-ci`; `editor_commands` says why.

## Changed
- The field `export.platform` of the Export panel is now `export.desktop`, `export.web` and `export.android`. Adapt: a script or a scenario that sets the platform ticks these boxes.
