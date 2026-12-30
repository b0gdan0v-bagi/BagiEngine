# The format of a project

A data-only app is a project folder that the program `BagiPlayer` opens. This is what the folder holds and what happens to it when it is opened.

## The folder
<!-- keywords: project folder, project.xml, config, assets, files of a project -->

- `project.xml`: the manifest. A folder without one is no project and is not opened.
- `config/SceneConfig.xml`: the scenes. It takes the place of the program's own scene file as a whole.
- `config/`: beside it, node files (`config/nodes/<name>.xml`, one node with its components), bindings documents and the other configs of the content.
- `assets/`: pictures, sounds, screens (`<name>.ui.xml`) and scripts (`assets/scripts/<name>.luau`).
- `sources/`: what assets are made from (generator scripts, `.blend` files). No part of the app: no export takes it, a send and the restore points do.
- `.mcp.json`, `opencode.json`, `.gemini/settings.json`: they connect a terminal agent to the editor's MCP server through the environment and hold no token. Two short notes for agents in the root of the project say the same as this guide. Leave them be.
- `.bagi-backup/`: the originals that an update of the format kept (below). No part of the app.

A project holds content and no settings of the program. A file of the folder takes the place of the program's file of the same path, so put no program config there (application, window, renderer, editor panels).

## The manifest
<!-- keywords: manifest, project.xml, app name, startScene, attributes -->

```xml
<project name="My App" startScene="Main" description="One line about it." engineVersion="0.1.0" contentVersion="1"/>
```

| Attribute | What it says | |
|-----------|--------------|-|
| `name` | the name of the app | required |
| `startScene` | where a run of the app starts and the scene the editor opens with; the editor's Play runs the open scene, whichever it is | required |
| `description` | one line about the app | optional |
| `engineVersion` | the engine that wrote the project last | written for you |
| `contentVersion` | the version of the content format the project was written in last | written for you |

The numbers of the example are only examples. Edit `name`, `startScene` and `description` through the document `config:project` (`doc_open(path="project.xml")`, then `doc_set` and `doc_save`; the editor refuses the save under `--content-overlay`, which covers `config/` and `assets/` only). A person may also edit the file while the program does not run.

Never write `engineVersion` or `contentVersion` yourself (the document refuses them: they are read only). Both are written when the project is made and by every save of its content through the tools (a script write included); the update of an older project writes `contentVersion`. Playing writes nothing.

## An Android app
<!-- keywords: android, apk, phone, package name, icon, orientation, versionCode, permissions -->

A project folder is made into an APK by the downloaded Mac editor (its Export window, the box Android), with no SDK, JDK or Python. From the engine's sources, on a machine with the Android SDK, its NDK and a JDK, so does `python3 tools/export/export.py build --project <folder> --config release --platform android`, run from the engine's folder. What the project says about its APK is optional:

- `android/app.json`: a JSON object with these keys and no other. `package` is the Android package name (default `dev.bagiengine.<name>`; a phone takes an APK of another package for another app). `label` is the name under the icon (default `name` of the manifest). `orientation` is `landscape` (default), `portrait` or `all`. `versionCode` is a whole number from 1 to 2099999999, which a phone never takes lower than the installed one (default the number of commits of the project's repository, 1 outside git and in the downloaded editor). `versionName` is the version a person sees (default the engine's).
- `android/icon.png`: the icon, a square PNG.
- `permissions.json`: what the app adds to the permissions and features of the engine's own manifest (`android.permission.VIBRATE` is there already, and naming it again is refused), as `{"android": {"permissions": [{"name": "android.permission.CAMERA"}], "features": []}}`.

A phone has no keys and no gamepad. Give the app things to press, or a `mouse="left"` row in its `config/InputActions.xml` for an action. An on-screen stick, button or look area gives a script its axis, its action or the mouse movement (topic `content`, "Touch controls"). A script that polls a name with neither a `mouse="left"` row nor such a control gets nothing there, whatever else can be pressed, and the export warns of each such name.

## Versions
<!-- keywords: version, contentVersion, older project, .bagi-backup, newer project -->

Content files carry `contentVersion` too. Before a program opens a project it reads the number of the manifest and of each content file:

- Newer than the program reads: the project is refused and nothing in it changes. Say to the person to update the editor, which only they do; do not lower the number.
- Older: the files are rewritten to the current format on open, and the originals go to `.bagi-backup/content-<N>/`, where N is the oldest number found. A dry run goes first, and when it finds a file it cannot bring up to date nothing is written and the open fails with its reasons.
- Older, but the program cannot do the update (a packaged build or a web page has no migration tool, or a content overlay is set): the project is refused with a line that says what to run.

A newer `engineVersion` alone is only a warning in the log.

## Templates
<!-- keywords: template, new project, starter, copy a project -->

A new project starts empty or from a template, a ready project folder the program ships: an empty one with one scene, and a few small apps made of data and scripts. Making one copies the files of the template into a new or empty folder and writes a manifest with your name for the app, the template's start scene and the current versions.

- The plain editor, the program `BagiPlayer` (Mac app: https://engine.bagiz.dev/editor-macos/), makes one: File, New app... An editor app that ships no project templates, such as the demo's, has no New app, no Open project and no export, and no project at all, and the browser editor has none either.

Content is changed with the content tools, never by writing its XML by hand. guide("content") has how.
