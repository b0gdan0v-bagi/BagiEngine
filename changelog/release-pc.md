# PC release: a game's Windows zip, the control server by the app's choice, release saves in the user's folder

- Version: 0.68.0
- Entry: release-pc
- Date: 2026-12-22
- Bump: minor

## Added
- `export.py build --app --play` makes an app's Windows package on Windows: `<Target>/<Target>.exe` (static C runtime and SDL, no editor) and `<Target>-windows-x64.zip`, with cooked config in release and `mode="Play"`. ctest `BagiDemoWindowsPlaySmoke` (Windows, label `extended`) unpacks and runs it outside the checkout.
- `be_add_app_executable(... VERSION x.y.z)`: the app's version (default the engine version) in the export manifest, in a Windows version resource and in `CFBundleShortVersionString` of an app's macOS app. The executable carries an icon: `<app root>/windows/AppIcon.ico`, else the engine's `tools/export/windows/AppIcon.ico`.
- `be_add_app_executable(... CONTROL_SERVER)` and `be_target_serves_control(<target> <var>)`; ctest `<Name>ControlRefused` for a build that refuses the control API.

## Changed
- The marker of a packaged executable: `PackagedContentRoots::bundle` is `perAppWrites`, and the per-user folder takes the program's name without `.exe`.
  Adapt: read `perAppWrites` where you read `bundle`.

## Breaking
- A release build of an app that does not declare `CONTROL_SERVER` refuses `--control`, `--mcp` and a config's `control` (exit non-zero) and ignores the editor's start request; its control smokes and scenario tests are not registered. Debug and editor builds keep the API.
  Adapt: an app that is driven over the control API in a release build (`/perf`, `/qa`, scenario replays on `macos-release`) adds `CONTROL_SERVER` to its `be_add_app_executable`.
- Every release desktop package (the plain export too) writes its saves, logs and user configs to the user's folder (`BagiEngine/<App>` of the system's per-user place), not beside the executable; a debug package still writes beside it. Saves left beside an older package are not moved.
  Adapt: a player's old saves of a plain release package are copied to the user's folder by hand if they matter.
