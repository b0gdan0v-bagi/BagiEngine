# Shader: a shader as content

A shader is content: `config/shaders/<Name>.shader` is its descriptor, `<Name>.slang` and `*.slangh` are its source and includes. The highest layer's file of a name wins, as for every content file, so a game can ship a shader without editing the engine. The engine's own shaders are in `config/shaders/` too: one `.shader` per `ShaderIds` name, the `ImGui` and `EmptyFragment` of the SDL GPU module (names private to it: a `PipelineDesc` cannot name them), and the sources `Draw2D`, `Lit3D`, `ShadowDepth3D`, `ImGui`, `EmptyFragment` with the includes `ShaderBindings.slangh` and `Skinning.slangh`. The backends still compile from there at build time and read the library from stage 2 on (`.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). `EmptyFragment.slang` has a stand-in `vsMain` because a descriptor needs a vertex entry; no backend takes it.

## The descriptor

`ShaderDescriptor` (`BE_CLASS`, read strictly by `ReadShaderDescriptor`: an unknown key, a repeated element, a malformed value or a bad field is a finding with its line). The name of the shader is the file stem, not a field.

```xml
<Shader source="Lit3D.slang" vertexEntry="vsMain" fragmentEntry="fsMain">
  <defines><item value="SHADOWED"/><item value="INSTANCED"/></defines>
</Shader>
```

- `source` is a file name in `config/shaders/`, never a path: nothing a content file says reaches another folder. `fragmentEntry` empty is a depth-only shader.
- `defines` are `NAME` or `NAME=value`, for every form; `webGlDefines` are added for the GLSL ES form only (the skinned shaders' `BAGI_STORAGE_TEXTURE` and `BAGI_STORAGE_ROW_TEXELS=<n>`, with `n` the row width the WebGL device fills: `ShaderFormArguments::kWebGlStorageRowTexels`). A shader with variants is one descriptor per variant over one source. A per-form table was not added: the 12 shaders of `ShaderIds` differ per form in nothing else.
- `FindShaderDescriptorFindings` holds the rules for a descriptor built in code too, and the compile calls it.

## The forms

`ShaderForm` is what a backend takes: `VulkanSpirv` (SPIR-V 1.3, default binding layout), `SdlSpirv` (1.0, the sets SDL's GPU API fixes per stage, chosen by `BAGI_SDL_VERTEX` / `BAGI_SDL_FRAGMENT`), `Metal` (source, entries keep their names) and `GlslEs` (SPIR-V 1.0 with `BAGI_UNIFORM_DRAW`, then `spirv-cross` to ES 3.00, the interface renamed `bagiVarying<n>`). All with `-matrix-layout-column-major`. `CompileShaderForms` makes one `slangc` run per form and stage (the entry is named per run, since `-o` follows its `-entry`) and one `spirv-cross` run per stage of the GLSL ES form; every argument is named once in `ShaderForms.h` and reproduces `cmake/BagiShaders.cmake` and the backend `CMakeLists.txt` files. Why those flags: `.claude/rules/rendering-module.md` (the push constant, the `buffer` blocks, the varying names) and `cmake/BagiShaders.cmake`.

- **Why processes, not a linked Slang:** the build already needs `slangc` and `spirv-cross` (`FindShaderTool` finds them as CMake does); a linked Slang is a vendored dependency with a licence row and a large build, and the web and a phone never compile. A compile in a program that has no tools (a release without a cook) is an error that says so.
- **The cook makes every form on every host,** Metal source too (CMake makes it on Apple only), so one cooked folder serves every platform.
- **The work folder** belongs to one compile while it runs: the tools write there and the compile removes every file it named, on success and on failure. The caller makes the folder and gives each concurrent compile its own.
- **Errors** name the form, the stage and the tool's message (`GlslEs Fragment stage of Lit3D.slang: slangc exited with 1: ...`), cut at `kMaxToolMessageChars`. `RunTool` (`Utils/CLAUDE.md`, "Tool processes") bounds the time and the output of each run.

## The interface

`ShaderReflection` is what a shader declares (`ShaderInterface`'s fields, owning; `ToInterface()` is the view `Render3D/ShaderInterface.h` has), read by `ReflectShader` from two `slangc -reflection-json` runs of the `VulkanSpirv` command (vertex entry, fragment entry) and never written by hand. The Vulkan form is the source because its default layout is the one the engine's slots are named in (`BAGI_TEXTURE(slot)` is index 0 of space `1 + slot`); the SDL layout moves the sets per stage.

- **Keys read** (`slangc` 2026.18, reflection version 1.1): `parameters[]` with `binding.kind` and `type.kind` (`constantBuffer` at `descriptorTableSlot` set 0 binding 0 is the frame block, a `pushConstantBuffer` the draw block, the size is `type.elementVarLayout.binding.size`); `entryPoints[0].parameters[]`, the `varyingInput` bindings walked field by field in declaration order (`index`, `count` for a matrix or an array), are the vertex locations; `entryPoints[0].bindings[]` with `used` says what the entry reads: the `texture2D` parameters of the fragment entry are the texture slots (in a space after 0, counted from 0 with no gap, at most `kMaxShaderTextureSlots`), the `structuredBuffer` of the vertex entry gives `storageStride`. The parameters list holds every global, used or not, so only `used` tells a texture that the vertex stage declares and does not read (the plain `Lit3D`) from one it reads.
- **A document that lacks a key it reads is a refusal that names the key** (`ParseShaderReflection`, which takes the two texts and runs no tool); so is a layout that is not the engine's (a texture outside `BAGI_TEXTURE`, a gap or an excess in the slots, two storage buffers). The text is a tool's output, never an assert.
- `FindShaderInterface(id)` (`Render3D/ShaderInterface.h`) is `Resolve(id)` of the library and its reflection, by value (a view into the library); `ShaderReflectionTest` checks that every shipped descriptor reflects and that the library gives that interface, `GpuInterfaceTest` that the pipeline descriptions of the code that draws match it. `CompileShader(name, request)` is `ReflectShader` and `CompileShaderForms` of one request, giving a `CompiledShader`.

## The `.shaderbin` container

`WriteShaderBinary` / `ReadShaderBinary` (`ShaderBinary.h` holds the layout and the limits): a magic, a version, the name, the interface and a table of `(form, stage, offset, size)` over the blobs. It is not the reflection `.bin` (`.claude/rules/reflection-module.md`, "Binary Format"): the blobs are bytes, there is no layout hash to stamp, and that stamp ties a file to the types of one executable, which a shader does not need.

- **A file nobody trusts** (a game's cooked folder, a download): every length, count and offset is checked against what is left before anything is sized by it, the counts and the total are bounded by named constants, and a refusal is one short ASCII line that never quotes the file. Fuzzed by `ShaderBinary` (`tests/Fuzz/CLAUDE.md`).
- **One shader, one set of bytes:** the table is in the order of `(form, stage)` and each blob starts where the one before ends, so a repeated entry, an overlap, a gap and trailing bytes are all refusals, and the writer gives back the file that was read. The write is deterministic, which the cook relies on to give the same bytes twice.
- A form the file lacks is allowed (a cook of fewer forms; `ShaderBlobs::Find` says null), but a form present has a vertex blob, and a fragment blob exactly when the reflection says the shader has a fragment stage.
- A version mismatch says which side is older. The version moves with the layout and nothing else: the code of a blob is the tools' business.

## `ShaderLibrary`

`ShaderLibrary` holds `CompiledShader`s by `ShaderId` (the file stem) and is the service a backend asks (`CoreManager::GetShaderLibrary()`; no backend reads it yet, stage 2 of `shader-assets` is on its way). Two ways to fill it, both through the `FileSystem` layers, and a problem with one file is a finding (`<virtual path>: <message>`) while the others still load:

- `LoadCooked` reads every `config/shaders/<Name>.shaderbin` (direct children of the folder only; the top layer's file of a name wins; a file whose name is not its stem is refused).
- `CompileDescriptors` compiles the `.shader` files whose name has no shader yet, so a cooked shader is never compiled again. `MakeShaderCompileRequest` (the cook uses it too) resolves the source through the layers, top first, and passes the `shaders` folder of every layer, top first, as the include folders: a game replaces a source or an include by shipping a file of the same name, and a source of an upper layer includes what a lower one holds. Missing tools are one finding for all the shaders (`CheckShaderCompileEnvironment`), not one each.

**The service is lazy.** `InitializeCoreServices` calls `IndexForRun`: `LoadCooked` and the names of the descriptors of every layer, nothing compiled and no tool started (12 shaders are about 100 tool runs, 15 s cold, and most of the test processes and every headless run never draw 3D). `Resolve(id)` is `Find`, else the descriptor of that name compiled through the cache (`ShaderCache::GetOrCompile`) and added, else null. A name no layer has is null and silent; a descriptor that does not build is one `LOG_ERROR` (name, form, stage, tool message) and is remembered as failed, so a frame does not run the tools again. The environment of a run is made at the first compile: `FindShaderToolPaths`, `DesktopRunForms()` (`VulkanSpirv`, `SdlSpirv`, and `Metal` on Apple; not `GlslEs`, which a desktop never takes, while a cooked file has every form) and a work folder `work-<unique>` inside the cache folder, removed with the library. `Index(fs, cache, environment, findings)` is the same with an environment given (a test's). `Refresh()` empties the library and indexes again, so a layer mounted since is seen; a pointer from `Resolve` is valid until then. The cook does not use the service (it has its own environment). Main thread only.

## Cache

`ShaderCache` (`ShaderCache.h`) keeps a compiled shader as `<folder>/<Name>-<key>.shaderbin`, so a process that needs a shader an earlier one compiled runs no tool. `GetOrCompile(name, key, compile)` reads the file, and on a miss or a file that does not read back as that shader it calls `compile` and writes the result.

- **The key is the SHA-256 of every input** and a missing input is a stale shader with wrong pixels and no error, so nothing is guessed: the cache format number (`kShaderCacheFormat`, bumped with `kShaderBinaryVersion` and with any flag of `ShaderForms.h`, which the key does not see), the descriptor text as it was read, the forms asked for, the tool versions, and the name and text of **every** `.slang` and `.slangh` in each layer's `shaders` folder, top layer first. The includes are found by `slangc`, not parsed here, so a file nobody includes still counts: a changed include, a file an upper layer adds or an override changes the key. Each part has its length before it. No path or time is in it, so checkouts and worker folders share entries. A file that cannot be read gives no key and the shader is compiled uncached.
- **Tool versions** are `slangc -version` and, for the GLSL ES form, `spirv-cross --revision`, asked once per process (`QueryShaderToolVersions`). A tool that does not say makes its shaders uncacheable, not failed.
- **A write is a rename:** the bytes go to a name of this process and thread and are renamed over the entry, so a reader sees a whole file or none and several test processes may fill one folder at once. A folder that cannot be made or written is one `LOG_WARNING` and no cache from then on; the shader still compiles. The engine never deletes an entry (`Clear()` is for tests).
- **The folder:** `BAGI_SHADER_CACHE` when set, else `SDL_GetPrefPath("BagiEngine", "shader-cache")` on a desktop (`ShaderCache::DefaultFolder()`); none on the web and a phone, which never compile. The library and the cook both compile through `CompileShaderCached` (the cook when it is given a cache); a release reads cooked files and never the cache.
