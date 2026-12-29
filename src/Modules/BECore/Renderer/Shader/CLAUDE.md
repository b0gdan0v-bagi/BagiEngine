# Shader: a shader as content

A shader is content: `config/shaders/<Name>.shader` is its descriptor, `<Name>.slang` and `*.slangh` its source and includes. The highest layer's file of a name wins, as for every content file, so an app can ship or replace a shader without editing the engine. The engine's own are there too: one `.shader` per `ShaderIds` name, the backends' own (`BackendShaderIds.h`, which a `PipelineDesc` cannot name) the `Terrain` material family's and the stock sprite materials' (`../Material/CLAUDE.md`, "A sprite shader": what an app's sprite shader is built on). All three backends read the library, nothing compiles a shader at build time, and **a new shader is a descriptor** and a source (`.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). The web and a phone have no `slangc` and read the `.shaderbin` files of a desktop cook (`.claude/rules/cmake-rules.md`, "Shaders"). `EmptyFragment.slang` has a stand-in `vsMain` only because a descriptor needs a vertex entry.

## The descriptor

The name of the shader is the file stem, not a field. The file is read strictly (`ReadShaderDescriptor`): an unknown key, a repeated element or a bad value is a finding with its line.

```xml
<Shader source="Lit3D.slang" vertexEntry="vsMain" fragmentEntry="fsMain">
  <defines><item value="SHADOWED"/><item value="INSTANCED"/></defines>
  <parameters><item name="tint" x="1" y="1" z="1" w="1" color="true"/><item name="gloss" x="0.5"/></parameters>
</Shader>
```

- `source` is a file name in `config/shaders/`, never a path: nothing a content file says reaches another folder. `fragmentEntry` empty is a depth-only shader.
- `defines` are for every form; `webGlDefines` are added for the GLSL ES form only (the storage texture that stands in for a storage buffer). A shader with variants is one descriptor per variant over one source.
- `parameters` gives a field of the material block ("The interface") what the reflection cannot: the default of a material that sets none (an unwritten `x y z` is 0 and `w` is 1; a field with no item is all zero) and `color` for a `float3` or `float4` written as sRGB and packed linear (alpha is not converted). A name that is no parameter fails the compile.

## The forms

`ShaderForm` is what a backend takes: `VulkanSpirv`, `SdlSpirv` (the sets SDL's GPU API fixes per stage), `Metal` (source, entries keep their names), `GlslEs` (SPIR-V, then `spirv-cross` to ES 3.00) and `Wgsl` (source for WebGPU, a module per entry point, which keeps its name). `ShaderForms.h` is the one place that names the tool arguments; why those flags: `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D".

- **`Wgsl` is rewritten after `slangc`** (`WgslRewrite.h`, by `CompileShader()`; `CompileShaderForms()` alone gives the tool's text). `slangc` numbers a WGSL vertex input after the index of its semantic, not after `[[vk::location]]`, so the reflected locations are written into the vertex entry's inputs, in declaration order. It also leaves `@interpolate` on the plain copy of a fragment's input struct, which WGSL refuses, so that is dropped.
- **Processes, not a linked Slang:** the cook already needs `slangc` and `spirv-cross` (`FindShaderTool`: `VULKAN_SDK`, then `PATH`); a linked Slang is a vendored dependency with a licence row and a large build, and the web and a phone never compile. A compile with no tools is an error that says so.
- **A minimum `slangc`** (`ShaderToolRun.h`): `CheckShaderCompileEnvironment` refuses an older one before any compile, since it writes a structured buffer's element without `sizes` and the reader keeps one form. A version text that does not read passes, and the compile speaks.
- **The cook makes every form on every host,** Metal source too, so one cooked folder serves every platform.
- **`GlslEs` is read by the WebGl device** (`FindGlslEsProgram`) **and `Wgsl` by a WebGPU one** (`FindWgslProgram`); only a cook makes them, so a shader without its blob is one `LOG_ERROR` and no program.
- **A work folder** belongs to one compile while it runs, and the caller gives each concurrent compile its own.

## The interface

`ShaderReflection` is what a shader declares (`ToInterface()` is the view `Render3D/ShaderInterface.h` has), read by `ReflectShader` from `slangc -reflection-json` of the `VulkanSpirv` command and never written by hand. The Vulkan form is the source because its default layout is the one the engine's slots are named in (`BAGI_TEXTURE(slot)`); the SDL layout moves the sets per stage.

- **What is read:** the `Frame` and `Draw` blocks, the vertex locations (in declaration order), the texture slots of the fragment entry (from 0 with no gap; a `BAGI_SCREEN_TEXTURE` is the one after them, marked `screenTexture`) and `storageStride` of the vertex entry's `structuredBuffer`. The parameter list holds every global, used or not, so only `used` tells a texture a stage declares from one it reads.
- **The material block** is the Draw block (`BAGI_DRAW_BLOCK`): each `float`, `float2`, `float3` and `float4` field is a parameter; matrices and other types are not. It is bounded by `kMaxDrawConstantsBytes`. The type of every Draw block, one with no material parameter too (the fade's, `LodFade.slangh`), is named `DrawConstants`: ES 3.00 has no binding numbers, so `GlslEsBlockSlot()` tells the slot by that name. ctest holds it for the shipped shaders; an app's shader is checked by nothing on the desktop.
- **Parameters lie at the same byte in every form,** or the compile refuses the shader: offsets are read from the std430 layout of the Vulkan form, while Metal takes 16 bytes for a `float3` and std140 (SDL GPU, GLSL ES) 16 for each element of an array, so a float behind either would be read elsewhere with no error. Give each `float3` 16 bytes of its own, and put the floats before an array or a struct (a `float4x4` and an array of `float3`, `float4` or `float4x4` are safe).
- **`Wgsl` has the same bytes:** what the refusal above lets through lies where the Vulkan form has it, and so did every field of the engine's `Frame` and `Draw` blocks in `slangc`'s WGSL reflection. Only a block's own size may differ, rounded up to 16 as `drawConstantsSize` is. A matrix is read as columns, as in the other forms (seen in the emitted code).
- **A missing key or a layout that is not the engine's is a refusal that names it** (`ParseShaderReflection`, which runs no tool). The text is a tool's output, never an assert.
- `FindShaderInterface(id)` is the reflection of the resolved shader. `GpuInterfaceTest` holds the pipeline descriptions of the code that draws to it.

## The `.shaderbin` container

`ShaderBinary.h` holds the layout, the limits and the refusals. It is not the reflection `.bin` (`.claude/rules/reflection-module.md`, "Binary Format"): the blobs are bytes, with no layout hash to stamp.

- **A file nobody trusts** (an app's cooked folder, a download) is checked before anything is sized by it; fuzzed by `ShaderBinary` (`tests/Fuzz/CLAUDE.md`).
- **One shader, one set of bytes:** the write is deterministic, which the cook relies on to give the same bytes twice.
- The interface carries the texture names and the parameters with their defaults, so a program that reads a cooked file knows what a material may set.
- The version moves with the layout and the list of forms, nothing else: the code of a blob is the tools' business.

## `ShaderLibrary`

`ShaderLibrary` holds `CompiledShader`s by `ShaderId` and is what a backend asks (`CoreManager::GetShaderLibrary()`). `LoadCooked` reads the `.shaderbin` files of the `FileSystem` layers, `CompileDescriptors` compiles the `.shader` files with no shader yet, so a cooked shader is never compiled again. A problem with one file is a finding and the others still load. `MakeShaderCompileRequest` (the cook's too) takes the source from the top layer that has it and includes from every layer, top first, so an app replaces a source or an include by a file of the same name. `slangc` looks for a quoted include beside the including file before any `-I` folder, so when a `.slangh` name is in two layers `CompileShader` compiles from copies of all the files in the work folder, the top layer winning (`ShaderSourceView.h`); errors name the real files, and the text forms carry no `#line`, which would name the work folder.

**The service is lazy.** At start-up `IndexForRun` loads the cooked files and notes the names of the descriptors, with nothing compiled and no tool started: compiling all takes many tool runs, and most test processes and headless runs never draw 3D. `Resolve(id)` compiles a missing one through the cache. A name no layer has is null and silent; a descriptor that does not build is one `LOG_ERROR` and is remembered as failed, so a frame does not run the tools again. A tool that did not run (not found, not started, not ended in time) says nothing about the shader, and one stall must not turn every later draw into "not installed": a search that found nothing is made again, and a shader whose compile it was is asked again, each `kMaxShaderToolAttempts` times at most. A desktop run makes the forms of `DesktopRunForms()` (neither `GlslEs` nor `Wgsl`). `Refresh()` indexes again, so a layer mounted since is seen; a pointer from `Resolve` is valid until the shader is replaced ("Reload") or the library is refreshed. The cook does not use the service. Main thread only.

## Reload

A newer build takes the place of a shader in two halves, so the tools run off the main thread: `ShaderReloader` (owned by `CoreManager`), for a program whose `FileWatcher` runs (`FileSystem/CLAUDE.md`, "FileWatcher", "The setting"), prepares a job on the main thread, compiles it on a background task and applies it with `Replace` or `ReportProblem` in `Update()`.

- **Affected:** a `.shader` names its own shader, asked for or not. A `.slang` names the asked-for shaders whose `source` it is; a `.slangh` all asked for, since includes are not parsed. So **an included file is a `.slangh`**: a `.slang` that another includes rebuilds only the shaders it is the `source` of. The backends' own shaders are never reloaded: a backend makes its pipeline once.
- It is the descriptor that is built, so a shader read from a cooked file is reloaded too where a descriptor and the tools are there.
- **Refused like a failed build** (`Render3D/ShaderReplacementCheck.h`): a build that no longer fits the pipeline the engine draws the shader with, or an engine shader with another number of texture slots. Without it the pass that uses the shader would stop drawing.
- **Keep the last good one:** a problem never removes the shader in use. `GetProblems()` holds one per shader until a `Replace` or a `Refresh`, or until its descriptor is deleted; the editor's Shaders panel lists them (`src/Widgets/Shaders/CLAUDE.md`).
- **Stale users:** `GetRevision()` moves at every `Replace`, and `RenderEvents::ShaderReplacedEvent` says it at once. A first compile by `Resolve` is no replacement.
- **Who remakes:** `Renderer3D` (its own and the materials') and `GpuPainter2D` remake their pipelines at the next draw (`Gpu/PipelineRemake.h`); one the device refuses stays the old one. A pipeline an app made from its own `PipelineDesc` is the app's to remake (the event).

## Cache

`ShaderCache` keeps a compiled shader as `<folder>/<Name>-<key>.shaderbin`, so a process that needs a shader an earlier one compiled runs no tool.

- **The key is the SHA-256 of every input,** as a missing one is a stale shader with wrong pixels and no error: the cache format number (`kShaderCacheFormat`, bumped with `kShaderBinaryVersion` and with a changed rewrite of a tool's output, which is code the key does not see), the descriptor text, the forms, the tool versions, the arguments the tools get (from the builders that run them, so a changed flag is a new key), and the name and text of **every** `.slang` and `.slangh` of every layer (includes are found by `slangc`, not parsed). No path or time is in it, so checkouts and worker folders share entries. An input that cannot be read, or a tool that does not say its version, compiles the shader uncached.
- **The tools read the files themselves,** so the key is computed again after the compile and a shader whose inputs moved is returned and not stored, else a text saved meanwhile would be cached under the old one.
- **A write is a rename,** so a reader sees a whole file or none and test processes may fill one folder at once. A folder that cannot be written is one warning and no cache; a refused rename (Windows, the entry is open) only drops the new file. The engine never deletes an entry.
- **The folder:** `BAGI_SHADER_CACHE`, else the per-user folder on a desktop; none on the web and a phone. A release reads cooked files and never the cache.

## An app ships a shader

A `<Name>.shader` and `<Name>.slang` in the app's `config/shaders/` are found by the first `Resolve`, compiled (or cooked by the app's `<Name>Cook`), and a `PipelineDesc` that names the shader draws with it on every backend. The desc is the app's half of the contract: vertex and instance layouts, block sizes, texture slots and storage stride must equal the reflected interface, or the pipeline is refused with the shader named (`ValidatePipelineShader`); a name no layer has is refused the same way. A source takes the engine's `ShaderBindings.slangh` (declare the Frame block before the Draw block, the textures in slot order). `tests/Common/GpuGameShaderCases.h` is the worked example. A layer mounted later is seen only after `Refresh()`. A web page and an APK take the app's `.shaderbin` files from the cook: an app with its own shader and no cook stops the web configure and the bundle.

**Shared helpers:** what two shaders share lives in a `.slangh` with `#pragma once`, under a name specific enough that an app's file of the same name does not replace it by accident. `Sprite2D.slangh` brings `Srgb.slangh` into every sprite shader, so its function names are taken there.
