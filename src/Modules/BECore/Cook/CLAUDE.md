# Cook: XML content to binary content

A release build reads `config/*.bin` instead of parsing XML (`Config/CLAUDE.md`, "Binary configs"; the format: `.claude/rules/reflection-module.md`, "Binary Format", content mode). The **cook** turns the XML a developer edits into those files. XML stays the source; nobody edits a `.bin`, and no content file of a game changes.

## Why it runs in the game's executable

Every `.bin` starts with a content stamp: the root type and its **layout hash** (`ComputeLayoutHash`), which covers the types linked into the program that reads it, the derived types of factory bases included. Only the game's own executable has the game's types, so a separate cook program would stamp every file with another hash and the loader would refuse all of them. The cook is therefore a mode of every game executable (`src/main.cpp`, before `Application::Initialize`):

- `<exe> --cook=<dir> [--cook-verify]`, and the custom target `<Name>Cook` (not in `ALL`; output `build/<preset>/cooked/<Name>`, always with `--cook-verify`).
- `ParseCookArguments` (`CookCommand.h`): a bad flag, an empty `<dir>`, a repeated `--cook` or `--cook-verify` without `--cook` is a message on stderr and exit code 2. `RunCookCommand` returns 0, or 1 when any row failed.
- **Lifecycle:** `main` calls `Application::RunCook`, which calls `CoreManager::OnCookInit` (the file system with its mounts and the task manager that `ConfigManager` loads on, nothing else: no window, GPU, logger, audio or widgets) and `OnCookDeinit` after. `InitializeCoreServices` is not used: it opens `engine.log` and starts runtime work a cook must not. The report goes to stdout (no log sink exists at that point).

## Output and what is cooked

`CookContent` (`ContentCook.h`) writes **one output folder per source layer**: `<dir>/layer<k>/config/<relative path>`, `k = 0` the lowest layer. The layers, the one-stem-per-layer rule and the web overlay keep the meaning they have for the XML; a merged tree would need its own "which layer wins". `<dir>/layer*` is removed first; an output folder inside a content root, and a `.xml` and a `.bin` of one stem in one layer, are `Failed`. The walk is sorted and leaves out dot files and ImGui's `imgui.ini` (a window layout, which may lie in `config/`), so the same inputs give the same bytes (`ListContentFiles` is shared with the verify).

A layer's `*.md` (`IsSkippedByCook`) is not written and is listed `Skipped`: a release never reads a developer's notes, so the verify refuses one in a cooked layer.

**Content roots** (`ContentRootRegistry`, "Registering a content root") are cooked by the same call, after the configs: per root and per layer of the root's mount, the files below `<layer>/<folder>/` (`ListContentRootFiles`, the same sorted walk) go to `<dir>/layer<k>/<mount>/<folder>/<relative>`, where `k` counts the layers of **that mount**, not of `config` (a mount with fewer layers is numbered differently, which the release's shipping step follows). A `.asset.xml` of a type folder is read by `OpenContentXml` (strict, so the findings of the read, the close of its scopes included, fail the file) and written as `.asset.bin` with the stamp of the folder's type; the `visual` and `editor` parts are not written, since a release reads the logic part only. Both forms of one document in one layer, a document outside a type folder and any finding are `Failed` and leave no `.bin`; a `*.md` is `Skipped`; any other file, a source `.asset.bin` included, is `Copied`; a hidden folder is no content. A `CookRow` has a `mount` (default `config`) and its `path` is relative to the layer of that mount; the report prints `layer<k>/<mount>/<path>`. A root whose mount has no layer is a `Failed` row, and the layers of a root's mount are guarded as the `config` and `assets` ones are (an output folder inside one is refused).

What any other file of `config/` becomes is decided by its root element, then by the registry:

1. Root `SceneManager`: node references expanded as `LoadSceneManager` expands them (the node loader sees every layer; an expansion warning, a patch without a target, fails the file), then stamped `SceneManager`. A node file, root `node`: stamped `SceneNode` (a node of a subclass fails: the binary root carries no type); it keeps its relative path (`nodes/X.bin`) because `<node ref="nodes/X"/>` finds it there. The references it nests are expanded the same way, from all layers, with the file itself in the chain, so a cycle or a stale nested patch fails the file; the `.bin` holds the instances, each with its `sourceRef`, and no reference.
2. A stem with a cooker in `ContentCookRegistry`: read under `DiagnosticsMode::Error`, written with the stamp of its root type.
3. Anything else is **copied** byte for byte and listed `Copied`.

**The failure rule: any finding fails the file** (an unknown key, a malformed number under strict values, a content version that is not `kContentVersion`, an expansion error, a parse error), and no `.bin` is left for it. This is where `--strict-config` findings are caught for a release. Under that flag the cook also reads of strict layout (`ConfigManager::IsStrictLayout`), so a layout fault fails the file too; the scene reads of `CookSceneElement` are not of strict layout.

The engine's copied files, each with its reason (checked by `ContentCookEngineConfigTest`, which fails for a shipped file that is neither cooked nor listed): `TextConfig`, `UIConfig` (read by hand, entry `config-xmlnode-by-hand`), `SDLWindowConfig` (the path in `ApplicationConfig` names its `.xml`), `ParticlePresets` (editor data read through the file system, like `FieldHelpConfig`), `WidgetsConfig` (the editor widgets' `Initialize` starts runtime state, ImGui among it, so a cook would abort; Game mode never reads it, and a build without the editor cannot read its types). Making those widgets safe to read without ImGui would let it be cooked: an entry of its own. `GameWidgetsConfig` is cooked, but only the application executable has its widget types, so `--cook-verify` checks it.

## The cook in memory (`DocumentCook.h`)

`content_validate` cooks one document that need not be the file on disk: `CookNodeDocument` (what `CookContent` runs for a node file; it takes the node loader and the file's own reference) and `CookSceneElement` (one `<scene>`). Nothing is written. A scene is read as detached nodes (`Scene/SceneDetachedRead.h`), not through `LoadSceneManager`: the request runs in the program that plays the content, where no second copy of a scene may be wired. A rule of the scene cook that `CookContent` gets must reach `CookSceneElement` too.

## Registering a config

A cooker is `{stem, rootType, cook, describe}` and, for a reflected type, `makeRoot` (an empty object of it, held by an `OwnedObject`): with it the Config Editor can edit the file as typed objects (`Widgets/ConfigEditor`), so the one registration gives both. A reflected type read as `MakeFromConfig<T>` reads it needs one line at namespace scope in a `.cpp` of its module: `CookableConfig<T> registrar{"Stem"};` (a plain struct is accepted too). `CookableConfigWith` takes the functions of a hand-written reader (`TextureLibrary`, root type `TextureLibraryFile`). The registry is a function-local static, so a namespace-scope registrar is safe; a second registration of a stem is an `ASSERT`. The engine's registrars are `EngineCookables.cpp` and `Games/GamesConfig.cpp`; a game registers its own beside its type. **A registration claims that the file reads the same from XML and from `.bin`**: register only when the verify below passes; a type whose `Serialize` is not the inverse of its read stays copied.

## Registering a content root

A game whose content is many documents of a few types (`assets/content/elements/gem.asset.xml`) registers a **content root** (`ContentRoot.h`) instead of a `CookableConfig` per file: `CookableContentRoot root{{.name = "game", .mount = "assets", .folder = "content", .types = {ContentRootFolderOf<GemAsset>("elements"), ...}}};` at namespace scope, in a `.cpp` beside the types. The folder below the root's folder names the type, the file name (below that folder, without the suffix, `/` separated) is the id others refer to the document by; `ClassifyContentPath` is the one place that decides it. The document is `<asset><sim><Type .../></sim></asset>` (`part`, `sim` by default). `ContentRootFolderOf<T>` reads `T` strict (layout and values), as the engine's own cooker does. `Register` refuses with an `ASSERT` (the first stays) a root on the mount `config` (the config cook owns it), a repeated name or type folder, an empty or nested type folder and a suffix that does not end in `.xml`. **A registration claims that a document reads the same from XML and from `.bin`**, as for a config: a cooker whose `cook` drops or changes a field is what the verify finds. A file with the document suffix directly in the folder or in a folder no type names is `Misplaced`, so the cook and the load can refuse it.

## The read of a content document

`ContentRootRead.h` is what a game's loader calls. `ListContentRootDocuments(fileSystem, root)` gives the documents the layers of the mount resolve to, and `OpenContentRootDocument` opens one: from XML in a dev tree, from the stamped `.bin` in a cooked one, whichever the layers hold (a release ships the cooked layer in the place of the folder). The upper layer wins whatever the extension; both forms in **one** layer, or a document outside a type folder, is an entry of `errors` (for both forms the name is then absent from every layer, as for a config), so the loader refuses what the cook refuses.

`OpenContentXml` (pure text, no engine service) gives a `ContentDocumentReader` positioned inside `<asset><part><Type>`: strict layout and values, `DiagnosticsMode::Error`, the part's purpose filter. The other parts are asked for with `HasKey`, never entered: a release does not read them and an editor reads them with its own reader, but a second `<visual>` is still a finding. **A read is clean only after `Finish`**: an unknown key, a second object and a repeated element are found when the scopes close, which `Finish` does. `OpenContentBinary` refuses a stale layout hash, a damaged file and the stamp of another type than the folder's with the loader's message.

## VerifyCooked

`VerifyCooked` (`ContentVerify.h`) reads each layer's cooked tree and its source through two `ConfigManager`s and compares the text each cooker's `describe` gives (scenes through `LoadSceneManagerFromConfig`, node files through the node loader, the source one expanded as the cook expands it: the file of the layer under check, what it nests from all layers). A difference is a `Failed` row with the first differing line; a `.bin` the cook did not write, or one `ConfigManager` refuses, is `Failed`. It is the guard that the path a release runs is the path developers run. Each layer is checked on its own, so a file an upper layer shadows is verified too.

A game runs it in `ctest` with `be_add_game_cook_test(<ExeTarget>)` in its CMakeLists (entry `<ExeTarget>CookVerify`, label `smoke`, no window or port); no test code of its own.

## Web package

The page reads the cooked files too: `cmake -DENGINE_WEB_COOKED_DIR=<dir>` (a folder `<Name>Cook` wrote) preloads `<dir>/layer0/config` and `layer1/config` in place of the ENGINE and GAME `config/`; `assets/` and the WEB layer stay as they are. A cooked scene or node file holds the node files it refers to as they were at the cook: an XML override of one in the WEB layer does not reach them. A missing folder or layer stops the configure and names `<Name>Cook`. Cook a desktop build with the **same type set as the web build (no editor)**: the layout hash does not depend on the compiler or platform, but it does on the types.

## How a game follows

After `Update engine`: build the release preset, run `<Name>Cook` (or `<exe> --cook=<dir> --cook-verify`) and ship `<dir>/layer*/config` in place of the `config/` folders. A game's content files do not change. A change to any cooked type moves its hash: cook again (a stale `.bin` is refused with a message that says so).
