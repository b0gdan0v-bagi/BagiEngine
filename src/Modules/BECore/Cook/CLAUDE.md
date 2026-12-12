# Cook: XML content to binary content

A release build reads `config/*.bin` instead of parsing XML (`Config/CLAUDE.md`, "Binary configs"; the format: `.claude/rules/reflection-module.md`, "Binary Format", content mode). The **cook** turns the XML a developer edits into those files. XML stays the source; nobody edits a `.bin`, and no content file of a game changes.

## Why it runs in the game's executable

Every `.bin` starts with a content stamp: the root type and its **layout hash** (`ComputeLayoutHash`), which covers the types linked into the program that reads it, the derived types of factory bases included. Only the game's own executable has the game's types, so a separate cook program would stamp every file with another hash and the loader would refuse all of them. The cook is therefore a mode of every game executable (`src/main.cpp`, before `Application::Initialize`):

- `<exe> --cook=<dir> [--cook-verify]`, and the custom target `<Name>Cook` (not in `ALL`; output `build/<preset>/cooked/<Name>`, always with `--cook-verify`).
- `ParseCookArguments` (`CookCommand.h`): a bad flag, an empty `<dir>`, a repeated `--cook` or `--cook-verify` without `--cook` is a message on stderr and exit code 2. `RunCookCommand` returns 0, or 1 when any row failed.
- **Lifecycle:** `main` calls `Application::RunCook`, which calls `CoreManager::OnCookInit` (the file system with its mounts and the task manager that `ConfigManager` loads on, nothing else: no window, GPU, logger, audio or widgets) and `OnCookDeinit` after. `InitializeCoreServices` is not used: it opens `engine.log` and starts runtime work a cook must not. The report goes to stdout (no log sink exists at that point).

## Output and what is cooked

`CookContent` (`ContentCook.h`) writes **one output folder per source layer**: `<dir>/layer<k>/config/<relative path>`, `k = 0` the lowest layer. The layers, the one-stem-per-layer rule and the web overlay keep the meaning they have for the XML; a merged tree would need its own "which layer wins". `<dir>/layer*` is removed first; an output folder inside a content root, and a `.xml` and a `.bin` of one stem in one layer (node files counted apart, as `ConfigManager` does), are `Failed`. The walk is sorted and leaves out dot files and ImGui's `imgui.ini` (a window layout, which may lie in `config/`), so the same inputs give the same bytes (`ListContentFiles` is shared with the verify).

A layer's `*.md` (`IsSkippedByCook`) is not written and is listed `Skipped`: a release never reads a developer's notes, so the verify refuses one in a cooked layer.

What any other file becomes is decided by its root element, then by the registry:

1. Root `SceneManager`: node references expanded as `LoadSceneManager` expands them (the node loader sees every layer; an expansion warning, a patch without a target, fails the file), then stamped `SceneManager`. A node file, root `node`: stamped `SceneNode` (a node of a subclass fails: the binary root carries no type); it keeps its relative path (`nodes/X.bin`) because `<node ref="nodes/X"/>` finds it there. The references it nests are expanded the same way, from all layers, with the file itself in the chain, so a cycle or a stale nested patch fails the file; the `.bin` holds the instances, each with its `sourceRef`, and no reference.
2. A stem with a cooker in `ContentCookRegistry`: read under `DiagnosticsMode::Error`, written with the stamp of its root type.
3. Anything else is **copied** byte for byte and listed `Copied`.

**The failure rule: any finding fails the file** (an unknown key, a malformed number under strict values, a content version that is not `kContentVersion`, an expansion error, a parse error), and no `.bin` is left for it. This is where `--strict-config` findings are caught for a release. Under that flag the cook also reads of strict layout (`ConfigManager::IsStrictLayout`), so a layout fault fails the file too; the scene reads of `CookSceneElement` are not of strict layout.

The engine's copied files, each with its reason (checked by `ContentCookEngineConfigTest`, which fails for a shipped file that is neither cooked nor listed): `TextConfig`, `UIConfig` (read by hand, entry `config-xmlnode-by-hand`), `SDLWindowConfig` (the path in `ApplicationConfig` names its `.xml`), `ParticlePresets` (editor data read through the file system, like `FieldHelpConfig`), `WidgetsConfig` (the editor widgets' `Initialize` starts runtime state, ImGui among it, so a cook would abort; Game mode never reads it, and a build without the editor cannot read its types). Making those widgets safe to read without ImGui would let it be cooked: an entry of its own. `GameWidgetsConfig` is cooked, but only the application executable has its widget types, so `--cook-verify` checks it.

## Shaders

A shader is content (`Renderer/Shader/CLAUDE.md`): each `config/shaders/<Name>.shader` becomes `layer<k>/config/shaders/<Name>.shaderbin`, row `Cooked`, holding the interface and the code of every form (Vulkan SPIR-V, SDL SPIR-V, Metal, GLSL ES) on every host. `.slang` and `.slangh` are `Skipped` (`IsSkippedByCook`; a release reads only the `.shaderbin`, so `VerifyCooked` refuses a source in a cooked layer). The source and the includes are looked up in every layer, top first, so a layer's descriptor can use a source or an include of another layer; a game ships a shader of its own, or replaces an engine one, by files of that name.

- **The cook runs `slangc` and `spirv-cross` as processes** (`FindShaderToolPaths`, the Vulkan SDK or `PATH`), found when the first descriptor needs them; their output goes to `<outDir>/.shader-work`, removed at the end. A cook of a tree with no `.shader` needs no tool. With no `slangc` a layer that holds a descriptor has one `Failed` row for all of them, and a layer without one cooks as before.
- **The cache is optional.** `CookContent` takes a `ShaderCache*` (`Renderer/Shader/CLAUDE.md`, "Cache"): the `--cook` command (`RunCookCommand`) and the test of the engine's own `config/` pass the machine's, so the engine's 14 shaders are compiled once per machine and not once per process; a unit test of the cook passes none and is hermetic. A cached cook writes the bytes of an uncached one: the key holds every input. The engine's own shaders are `config/` content, so they are cooked with the rest and `VerifyCooked` checks them.
- **The failure rule is the config rule:** a descriptor with a finding, or one that fails in any form, is `Failed` (the finding, or the form, the stage and the tool's message) and writes no `.shaderbin`; the other shaders still cook. A `.shader` and a `.shaderbin` of one stem in one layer is `Failed`, as `.xml` and `.bin`; so is a `.shaderbin` of a source layer with no `.shader` (the cook writes it, never copies one). A `.shader` outside `shaders/` is a plain file and is copied.
- **`VerifyCooked`** reads each `.shaderbin` with `ReadShaderBinary` and runs no tool: its name is the stem, it holds the vertex blob of every form, and its fragment stage agrees with the descriptor. A `.shaderbin` of a cooked layer without a `.shader` in the source layer is `Failed` too, and so is one that is a copy of a source `.shaderbin` (a `.shaderbin` is written from a `.shader`, never copied).
- **A game follows** with nothing: after `Update engine` the cook it already runs (`<Name>Cook`) compiles its shaders, on a machine that has the Vulkan SDK.

## The cook in memory (`DocumentCook.h`)

`content_validate` cooks one document that need not be the file on disk: `CookNodeDocument` (what `CookContent` runs for a node file; it takes the node loader and the file's own reference) and `CookSceneElement` (one `<scene>`). Nothing is written. A scene is read as detached nodes (`Scene/SceneDetachedRead.h`), not through `LoadSceneManager`: the request runs in the program that plays the content, where no second copy of a scene may be wired. A rule of the scene cook that `CookContent` gets must reach `CookSceneElement` too.

## Registering a config

A cooker is `{stem, rootType, cook, describe}` and, for a reflected type, `makeRoot` (an empty object of it, held by an `OwnedObject`): with it the Config Editor can edit the file as typed objects (`Widgets/ConfigEditor`), so the one registration gives both. A reflected type read as `MakeFromConfig<T>` reads it needs one line at namespace scope in a `.cpp` of its module: `CookableConfig<T> registrar{"Stem"};` (a plain struct is accepted too). `CookableConfigWith` takes the functions of a hand-written reader (`TextureLibrary`, root type `TextureLibraryFile`). The registry is a function-local static, so a namespace-scope registrar is safe; a second registration of a stem is an `ASSERT`. The engine's registrars are `EngineCookables.cpp` and `Games/GamesConfig.cpp`; a game registers its own beside its type. **A registration claims that the file reads the same from XML and from `.bin`**: register only when the verify below passes; a type whose `Serialize` is not the inverse of its read stays copied.

## VerifyCooked

`VerifyCooked` (`ContentVerify.h`) reads each layer's cooked tree and its source through two `ConfigManager`s and compares the text each cooker's `describe` gives (scenes through `LoadSceneManagerFromConfig`, node files through the node loader, the source one expanded as the cook expands it: the file of the layer under check, what it nests from all layers). A difference is a `Failed` row with the first differing line; a `.bin` the cook did not write, or one `ConfigManager` refuses, is `Failed`. It is the guard that the path a release runs is the path developers run. Each layer is checked on its own, so a file an upper layer shadows is verified too.

A game runs it in `ctest` with `be_add_game_cook_test(<ExeTarget>)` in its CMakeLists (entry `<ExeTarget>CookVerify`, label `smoke`, no window or port); no test code of its own.

## Web package

The page reads the cooked files too: `cmake -DENGINE_WEB_COOKED_DIR=<dir>` (a folder `<Name>Cook` wrote) preloads `<dir>/layer0/config` and `layer1/config` in place of the ENGINE and GAME `config/`; `assets/` and the WEB layer stay as they are. A cooked scene or node file holds the node files it refers to as they were at the cook: an XML override of one in the WEB layer does not reach them. A missing folder or layer stops the configure and names `<Name>Cook`. The page has no shader tool (`slangc` and `spirv-cross` are desktop programs), so a configure needs a cook either way: `-DENGINE_WEB_SHADER_DIR=<dir>` (the same folder) preloads each layer's `config/shaders` (the `.shaderbin` files) over the XML `config/`, whose `.slang` and `.slangh` sources the package leaves out (`--exclude-file`); the XML page of `export.py` and the default one take that. A shader cook has no same-type-set condition: its blobs hold no reflected type. With neither variable the configure stops and names the cook command. Cook a desktop build with the **same type set as the web build (no editor)**: the layout hash does not depend on the compiler or platform, but it does on the types.

## How a game follows

After `Update engine`: build the release preset, run `<Name>Cook` (or `<exe> --cook=<dir> --cook-verify`) and ship `<dir>/layer*/config` in place of the `config/` folders. A game's content files do not change. A change to any cooked type moves its hash: cook again (a stale `.bin` is refused with a message that says so).
