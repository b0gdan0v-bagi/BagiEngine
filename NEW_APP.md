# A new app in a repository of its own

An app lives in its own git repository and carries this engine as the git submodule `engine/`. Nothing in the engine names an app ([CLAUDE.md](CLAUDE.md), "Engine and apps").

## Make it

From a checkout of the engine, with Python 3.10+ and git:

```bash
python3 tools/newapp/new_app.py <folder>        # Windows: python tools\newapp\new_app.py <folder>
```

It asks for the app's name (CamelCase, `Chess`), the licence and the copyright holder; `--help` lists the options, `--no-input` takes every value from them. It writes a running app: a scene with a sprite and a button, a component and its test, the presets, a licence, `README.md` and the links to the engine's skills. It stages everything and commits nothing.

The names it uses: the executable `Bagi<Name>`, the module `<Name>Module`, the tests `<Name>Tests`. What an app is (the `IApp`, the CMake functions, the scene, the config): [src/Modules/Apps/CLAUDE.md](src/Modules/Apps/CLAUDE.md), "Adding an app".

## Build and run

```bash
cd <folder>
CI/setup_venv.sh                  # Windows: CI\setup_venv.bat
cmake --preset macos-debug        # Windows: windows-clang-debug
cmake --build --preset macos-debug
ctest --preset macos-debug
build/macos-debug/bin/Bagi<Name> --editor
```

Then commit: `git commit -m "Start Bagi<Name>"`. `.gitmodules` records the engine's address as it was given: change a local path before the repository is shared (`git submodule set-url engine <url>`).

The app's tests run 8 at a time, so they must be safe side by side ([.claude/rules/tests-module.md](.claude/rules/tests-module.md)).

## A guide for the agents in the editor

An agent that works in the app's editor knows the engine from the editor's own guide, and asks `guide("app")` what program it is in: the name, the version, the documents and the panels are read from the running program, so you write nothing for that. What only the app can tell (what its documents mean, how to edit them, the rules of its content) goes into a guide of its own, one file per topic in `mcp/guide/<topic>.md` of the app's root:

```markdown
# The maps of the game: how to open and change one

What a map is, in a few lines.

## Open a map
<!-- keywords: open map, tiles, level -->

1. `editor_command(id="document.open", argument="map/pond")` opens it.
```

The name of a topic starts with a letter, holds `a-z`, `0-9` and `_`, and is none of the engine's. The first line says what the topic is about: the card lists it. Each `## ` section is a recipe, one job from start to end, with its keywords under the heading; the agent finds it with `howto`. A call written as `name(...)` must be a tool of the editor's server. Run each recipe once before you commit it.

```bash
python3 engine/tools/control/export_app_guide.py --root .
```

It writes `assets/mcp/app.json`, which ships with the app: commit it with the sources and never edit it by hand. A source the server would refuse (over a limit, a taken name, an unknown call) writes nothing and says why. After the first export configure again (`cmake --preset`): the ctest `<Name>McpGuideCheck` then fails when the file no longer matches its sources. The editor reads the file when its MCP server starts, and only from the program: a project folder or a content overlay cannot add to the guide.

## Updating the engine

The commit of `engine/` moves only as a commit of the app. Before it, see what the move breaks and bring the content up to date:

```bash
python3 engine/tools/changelog/changelog.py breaking --since pointer --repo engine
python3 engine/tools/migrate/migrate.py --root .
git add engine && git commit -m "Update engine"
```

Each breaking change has an `Adapt:` line that says what the app does.

## Skills and agents

The engine's skills and agents are linked into the app's `.claude/`, not copied: change a skill in the engine, never through the link. On Windows the links need Developer Mode. Another skill is linked the same way (`ln -s ../../engine/.claude/skills/<skill> .claude/skills/<skill>`). The app's `README.md` has the line that registers the engine's MCP server for the skill `content-edit`.

## Release

- **Content.** The sources stay XML; build the release preset, run `<Name>Cook` ([Cook/CLAUDE.md](src/Modules/BECore/Cook/CLAUDE.md)) and ship `cooked/<Name>/layer*/config` in place of `config/`.
- **The control API** of a release build is the app's choice: `be_add_app_executable(... CONTROL_SERVER)`. Without it a release build refuses `--control` and `--mcp` (Debug and editor builds keep them), which is right for an app that ships to players; an app that `/perf`, `/qa` or a scenario replay runs in a release build declares it.
- **Version and icon:** `be_add_app_executable(... VERSION x.y.z)` (default the engine's) goes into the export manifest, the Windows version resource and the macOS app; the Windows icon is `windows/AppIcon.ico` of the app's root, else the engine's (`engine/tools/export/CLAUDE.md`).
- **A changelog of its own:** `changelog/version.txt` in the app's root turns it on and then gives the version (no `VERSION`): [tools/changelog/CLAUDE.md](tools/changelog/CLAUDE.md), "An app's changelog".
- **A package for players:** `python3 engine/tools/export/export.py build --project . --target Bagi<Name> --config release --app --play` (macOS: the app; Windows: `Bagi<Name>/` and `Bagi<Name>-windows-x64.zip`; unsigned, no installer). A release package keeps saves and `engine.log` in the user's folder.
- **Third-party notices.** When the app takes libraries, fonts or assets of others, it keeps its own `THIRD_PARTY_NOTICES.md` in the tables of the engine's; the release build adds its rows to the engine's.
- **In a browser:** [docs/guide/web-build.md](docs/guide/web-build.md). Deploying a page: `engine/tools/web/DEPLOY.md`.
- **Android:** `engine/tools/mobile/CLAUDE.md`, "Build targets".
- **A prototype from a web editor page** moves into the app with the skill [`script-port`](.claude/skills/script-port/SKILL.md).

## Permissions and usage texts

What an app needs beyond the engine's own it declares in `permissions.json` of its root (UTF-8; every key but an entry's `name` is optional):

```json
{
  "android": {
    "permissions": [{"name": "android.permission.BLUETOOTH", "maxSdkVersion": 30},
                    {"name": "android.permission.BLUETOOTH_SCAN", "neverForLocation": true}],
    "features": [{"name": "android.hardware.bluetooth_le", "required": false}]
  },
  "apple": {"usage": {"NSBluetoothAlwaysUsageDescription": "Bagi<Name> connects to your sensors."}}
}
```

A feature without `required` is required. A usage key is `NS...UsageDescription` or `NFC...UsageDescription`, its text one line. Anything unknown, misspelled, repeated or of a wrong type refuses the package.

- `android` goes into the manifest of the APK. A name the engine's manifest already declares (`mobile/android/AndroidManifest.xml.in`) is refused.
- `apple.usage` goes into the `Info.plist` of the app's macOS app and of the editor's macOS app of the app.

Java of the app's own lies in `mobile/android/java/` of its root, in package folders as usual; the APK compiles it beside SDL's activity and the engine's. Declaring a permission that Android asks the user for does not grant it: the app asks at run time (`SDL_RequestAndroidPermission`, or its own Java).
