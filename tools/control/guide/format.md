# The format of a project

A data-only app is a project folder that the program `BagiPlayer` opens. This is what the folder holds and what happens to it when it is opened.

## The folder
<!-- keywords: project folder, project.xml, config, assets, files of a project -->

- `project.xml`: the manifest. A folder without one is no project and is not opened.
- `config/SceneConfig.xml`: the scenes. It takes the place of the program's own scene file as a whole.
- `config/`: beside it, node files (`config/nodes/<name>.xml`, one node with its components), bindings documents and the other configs of the content.
- `assets/`: pictures, sounds, screens (`<name>.ui.xml`) and scripts (`assets/scripts/<name>.luau`).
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
