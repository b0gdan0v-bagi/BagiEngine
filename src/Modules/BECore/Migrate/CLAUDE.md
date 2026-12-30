# Migrate (BECore)

Rewrites content files, and the documents a step names, to what the engine reads. Here: the lossless XML model a step edits (`XmlTextDocument.h`; `XmlTextParser.h` is its own), the step API and registry, the engine's steps (`Steps/`), what they do to one file in memory, the run over a folder and the command of `BagiMigrate`. An older project is migrated on open by the program itself (`FileSystem/ProjectMigration.h`), so a program carries the engine's steps and the app steps linked into it. There is no other implementation: `tools/migrate/migrate.py` runs `BagiMigrate` (`tools/migrate/CLAUDE.md`). The one exception is that command's own pass over the headers of `.jsonl` scenario and replay files, which are no XML.

## Steps

- **A step** (`MigrationStep`, `MigrationStep.h`) is a plain function over the document that takes a file of its track one version up. It reads nothing else. It `Report`s what it changed and `Fail`s on an element it cannot carry over with the same behaviour, instead of guessing; an edit the model refuses is such a failure.
- **Documents** are the files of a `config` folder that carry no version: a bindings document, a panel asset (by root element), and `GamesConfig.xml`, `ApplicationConfig.xml`, `WidgetsConfig.xml`, `GameWidgetsConfig.xml`, `GameParticlePresets.xml` and `GameFieldHelpConfig.xml` (`<root>` configs, by their names too): the table in `MigrationRun.cpp`, where a new kind is added. A step may also name `documents`, run over each of them with its file name, and may rename one (`MigrationContext::Rename`). They are not content roots, since that would hide them from the config editor, give them an attribute strict reading refuses and run every frozen step over them. So nothing records that a rule ran: **a document rule changes nothing in what it wrote itself**, on every run. For the same reason the old names it rewrites are reserved: a file written today with one is rewritten too. A project is opened as older by its content files alone.
- **The engine's steps** are named in `Steps/EngineSteps.cpp`, one explicit list: this is a static library, so the linker would drop a step that only registered itself. **An app's step** is a source compiled into each program that migrates (`BagiMigrate` and every program of the app that must open older projects), with a static `MigrationStepRegistrar` and a track of its own, recorded as `contentVersion.<track>`.
- **`MigrationRegistry::Create`** refuses, naming the step and its `origin`: a gap, two steps from one version, a repeated name, an app's step on the engine's track. The engine's track runs first.
- **`ProcessContentFile` / `ProcessDocumentFile` / `ProcessManifest`** (`MigrationFile.h`) touch no file: the caller writes `after`, which is there only when every step succeeded and the file changes. A new text over the size limit of the engine's readers is a failure of the file and has no `after`. Holding back the stamp of a manifest whose content files or documents failed is the caller's too.
- Tests `tests/BECore/MigrationRegistryTest.cpp`, `MigrationFileTest.cpp`.

## The folder run and the command

- **`RunMigration`** (`MigrationRun.h`) prints nothing: it returns its lines and exit code, for the caller to print or log. Every file is processed before one is written, so a `check` run tells whether the whole folder would pass.
- **Documents are written first, then content files, manifests last.** A project is old only while a content file is, so one stamped before a document failed would never be migrated again. In place, a failed document therefore holds every content file that needs a step; `check` still lists them and `--out` writes them.
- **What cannot be read is not nothing:** a manifest, and an `*.xml` or a folder of a `config` folder, fails the run, `check` too (so a project is not opened on it). In `config` it may hold a document, so it holds the content files as a failed one does. An entry that is neither file nor folder to the OS (`FileKind::Other`: an offline cloud file, a link that leads nowhere) is read by the same names.
- **A rename** writes the new file and then removes the old one, so a run that stops between leaves both, and the next finishes it: a target with exactly the text it would write is the first half. Any other target that exists, a link or the source itself under another case too, fails the file before anything is written: it may hold what the user wrote since. A backup keeps the old name, `--out` writes the new one.
- **A user's folder may be in no version control.** A backup writes over nothing, and a file it cannot copy is left. A link to a folder is not entered; a link to a file is replaced by the new file, so what it names, maybe outside the folder, is not written. The new file has the default rights. A backup folder inside the root is marked (`kMigrationBackupMarker`), else the next run would migrate the originals. No run takes a backup or output folder in a `config` folder: leaving it out would skip content in silence.
- **`BagiMigrate`** (`tools/migrate/BagiMigrate.cpp`, `MigrationCommand.h` has the arguments): `--out DIR` puts the new texts there and leaves the sources, so that a diff can be made outside the program (`migrate.py --diff`). ctest `BagiMigrateCheck` holds the engine's own content current.
- Tests `tests/BECore/MigrationRunTest.cpp`, `MigrationInterruptTest.cpp` (unread files, a stopped run).

## The engine's steps

Each source file says what its step rewrites and refuses. A step is frozen: it writes what was right for its version and does not follow a later change of a component.

| From | Step | Source |
|------|------|--------|
| 1 | `ui-button-to-components` | `Steps/S0001UIButtonToComponents.cpp` |
| 2 | `ui-group-children-to-components` | `Steps/S0002UIGroupChildrenToComponents.cpp` |
| 3 | `ui-toggle-slider-to-components` | `Steps/S0003UIToggleSliderToComponents.cpp` |
| 4 | `ui-text-image-dropdown-to-components` | `Steps/S0004UITextImageDropdownToComponents.cpp` |
| 5 | `scene-component-enabled` | `Steps/S0005ComponentEnabled.cpp` |
| 6 | `transform-3d` | `Steps/S0006Transform3D.cpp` |
| 7 | `node-override-patches` | `Steps/S0007NodeOverridePatches.cpp` |
| 8 | `app-and-play-names` (documents only) | `Steps/S0008AppNames.cpp` |

- `Steps/ElementComposer` is what the composing steps write with, `Steps/ButtonComposer` the mapping of steps 1 and 2; a change of either changes what frozen steps write. `Steps/StepFunctions.h` declares what `EngineSteps.cpp` lists.
- A step that rewrites components or elements also treats what a `patch-add` holds and what a `patch-set` writes, whose names and place only its `at-path` says.
- What a step rewrote must not match it again. Where the new shape cannot be told from the old one, only the version stamp holds that, and the step's source says so.
- A position a step computes must not depend on the binary fraction or the compiler: decimal differences are `Steps/ExactDecimal`, and a source that does floating-point arithmetic is listed in `BECore/CMakeLists.txt` without contraction.
- **An engine change that moves the content format** (it renames or removes a reflected class or field a content file can name, moves a field, or turns a control into components) adds, in one commit: a `Steps/S<NNNN><Name>.cpp` from the current version, declared in `StepFunctions.h` and listed in `EngineSteps.cpp`; `<case>.before.xml` / `.after.xml` pairs in a folder of `tools/migrate/tests/fixtures/`, one per shape and rule (a refusal has no `after`; an `after` keeps the stamp of its `before`); a gtest that each gives the `after` bytes and stays unchanged when run again, and that the new form behaves as before (`ContentMigrationAfterTest`); `kContentVersion` + 1 (`Config/ContentVersion.h`, held to the last step by `MigrationRegistryTest`); and the engine's own content as `python3 tools/migrate/migrate.py --root .` rewrites it. An app's content is never edited by hand: its owner runs that command after updating the engine, and `todo-merge` names the step and the command in the changelog's `Migration` section.
- Tests `tests/BECore/MigrationStep*Test.cpp` over the fixture pairs of `tools/migrate/tests/fixtures/` (`tests/Common/MigrationFixtures.h`).

## The text model

The step fixtures (`tools/migrate/tests/fixtures/`) compare bytes, so a change of its layout rules changes what a migration writes.

- **Unchanged is byte equal, an edit touches what it names.** A start tag is held as its parts (the whitespace before each attribute, the text around `=`, the quote, the raw value, the whitespace before the bracket) and everything else as source text, so the diff of a migration stays reviewable. pugixml would re-indent the file and rewrite every attribute.
- **About text, not XML semantics.** It finds the tags and no more: a byte above ASCII is a letter of a name, no entity is expanded, no DTD is read. A character reference that names no character stays as written.
- **New content looks like the file:** its line ending, and the indentation step of the parsed source.
- **The input is a file nobody trusts** (an older project). `Parse` refuses with line and column: not UTF-8, not well-formed, longer or nested deeper than `ReaderLimits` allows. Those are the limits of the engine's readers, so a migration takes no file the engine would refuse for its size or depth. The document owns every element flat and nothing here recurses; the depth limit holds for edits too, so a walk over a model may recurse.
- **Refusal over half an edit:** `AddChild` and `ReplaceChildren` that answer an error changed nothing.
- **Trap:** `AddChild` to an element that stands inline and has no child elements drops its text and comments.
- Fuzz target `XmlText` (`tests/Fuzz/CLAUDE.md`), tests `tests/BECore/XmlTextDocumentTest.cpp`.
