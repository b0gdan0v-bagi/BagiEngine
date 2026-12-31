# Third-party notices

BagiEngine itself is under the Beerware licence (`LICENSE`). Everything below was written by others and keeps its own licence. An app
built on the engine contains the rows marked **ships** (always) or **ships if** (under the condition named); MIT, BSD, zlib, Apache 2.0
and OFL ask that their notice goes with the binary, so a released app carries the licence files named in the column `Licence file`.
A row marked **ships on the web** is part of a web page only ("Web builds"): no desktop or Android build contains it.
The rows marked **build only** are tools or test code that never reach a player.
What an APK takes from the NDK is in no table: the engine's build appends those texts to the notices file ("Android builds").

`CI/scripts/check_third_party_notices.py` (ctest `BagiThirdPartyNotices`) holds this file to the tree: every folder of `external/`,
every module of `src/Modules/` without a `CLAUDE.md` of its own (the engine's own modules have one), every font of `assets/fonts/` and
every source file that calls itself vendored in its first lines must have a row, each row's path must exist, and so must its licence
file. A new library adds its row here in the same commit.

`CI/scripts/third_party_notices_bundle.py` writes the file a release build carries (`THIRD_PARTY_NOTICES.txt`) from these tables: every
row except `build only` goes in with its condition, a row marked `ships on the web` only into a web build's file (`--platform web`),
each licence text once; a licence kept in a source file goes in as an excerpt. A
app's own `THIRD_PARTY_NOTICES.md` uses the same tables (paths relative to the app root, `In a game` read the same way) and adds its
rows to the file. A row that ships without a licence file is a to-do for "Open points": the bundle only says that no file is included.

## Libraries

| Path | Component | Version | Licence | Licence file | In a game |
|------|-----------|---------|---------|--------------|-----------|
| `src/Modules/EABase/EABase` | EABase (Electronic Arts) | 2.09.12 | BSD 3-Clause | `src/Modules/EABase/EABase/LICENSE` | ships |
| `src/Modules/EABase/EASTL` | EASTL (Electronic Arts) | 3.27.00 | BSD 3-Clause | `src/Modules/EABase/EASTL/LICENSE` | ships |
| `src/Modules/fmt` | {fmt} (Victor Zverovich) | 12.2.1 | MIT with the {fmt} binary exception (no notice needed for object code) | `src/Modules/fmt/LICENSE-exception` | ships |
| `src/Modules/imgui` | Dear ImGui (Omar Cornut) | 1.92.6 WIP | MIT | `src/Modules/imgui/LICENSE.txt` | ships (the editor; an app links it too) |
| `src/Modules/BECore/Control/JsonDoubleText.cpp` | Grisu2 and the number format of JSON for Modern C++ (Niels Lohmann, Florian Loitsch), ported; the UTF-8 decoder of `JsonWriter.cpp` (Björn Hoehrmann) is under the same text | 3.11.3 | MIT | `src/Modules/BECore/Control/JsonDoubleText.cpp` (its header) | ships |
| `src/Modules/pugixml` | pugixml (Arseny Kapoulkine) | 1.14 | MIT | `src/Modules/pugixml/LICENSE.md` | ships |
| `src/Modules/RmlUi` | RmlUi (core only) | 6.3 | MIT | `src/Modules/RmlUi/LICENSE.txt` | ships if `ENGINE_UI_RMLUI` |
| `src/Modules/stb` | stb_truetype (Sean Barrett) | 1.26 | public domain or MIT, the user's choice | `src/Modules/stb/stb_truetype.h` (end of file) | ships |
| `src/Modules/stb/stb_vorbis.c` | stb_vorbis (Sean Barrett) | 1.24 | public domain or MIT, the user's choice | `src/Modules/stb/stb_vorbis.c` (end of file) | ships |
| `src/Modules/stb/stb_image.h` | stb_image (Sean Barrett) | 2.32 | public domain or MIT, the user's choice | `src/Modules/stb/stb_image.h` (end of file) | ships |
| `src/Modules/dr_libs` | dr_flac (David Reid) | 0.13.4 | public domain or MIT No Attribution, the user's choice | `src/Modules/dr_libs/dr_flac.h` (end of file) | ships |
| `src/Modules/box2d` | Box2D (Erin Catto) | 3.2.0 | MIT | `src/Modules/box2d/box2d/LICENSE` | ships |
| `src/Modules/JoltPhysics` | Jolt Physics (Jorrit Rouwe) | 5.7.0 | MIT | `src/Modules/JoltPhysics/LICENSE` | ships |
| `src/Modules/Luau` | Luau, the VM and the compiler (Roblox) | 0.750 | MIT | `src/Modules/Luau/LICENSE.txt` | ships |
| `src/Modules/Luau` | The parts of Lua 5.1 inside Luau (Lua.org, PUC-Rio) | those of Luau 0.750 | MIT | `src/Modules/Luau/lua_LICENSE.txt` | ships |
| `src/Modules/basisu` | Basis Universal transcoder (Binomial LLC) | 2.50 | Apache 2.0 | `src/Modules/basisu/LICENSE` | ships |
| `src/Modules/basisu` | The attribution notices of Basis Universal, which its licence asks to keep with it | 2.50 | Apache 2.0 | `src/Modules/basisu/NOTICE` | ships |
| `src/Modules/basisu/zstd` | Zstandard (Meta), bundled with Basis Universal | 1.5.7 | BSD 3-Clause | `src/Modules/basisu/zstd/LICENSE` | ships |
| `src/Modules/basisu/encoder` | Basis Universal encoder with what it bundles: `3rdparty/` (the Android ASTC decoder, Apache 2.0; TinyEXR and its readers, BSD 3-Clause; TinyDDS and QOI, MIT), jpgd (public domain or Apache 2.0) and pvpngreader (public domain) | 2.50 | Apache 2.0; the bundled files as listed, each in its header | `src/Modules/basisu/LICENSE` | build only (the desktop tool that cooks textures) |
| `src/Modules/tracy` | Tracy Profiler client (Bartosz Taudul) | 0.15.0 | BSD 3-Clause; its `libbacktrace` BSD 3-Clause | `src/Modules/tracy/LICENSE` | ships if `ENGINE_PROFILER_TRACY` (profile builds only) |
| `src/Widgets/Icons/IconsLucide.h` | IconFontCppHeaders (Juliette Foucaut, Doug Binks) | commit 780f044 | zlib | `src/Widgets/Icons/IconsLucide.h` (its header) | ships with the editor |
| `config/shaders/TerrainDetile.slangh` | pcg2d, the hash of the terrain detiling (Mark Jarzynski, Marc Olano) | branch master, read 2026-12-31 | MIT | `config/shaders/TerrainDetile.slangh` (its header) | ships |
| `external/SDL` | SDL 3 (Sam Lantinga and contributors) | release-3.2.0 | zlib (its `src/hidapi` is used under its BSD option) | `external/SDL/LICENSE.txt` | ships |
| `external/SDL_image` | SDL_image 3 (with its own stb_image) | release-3.2.0 | zlib | `external/SDL_image/LICENSE.txt` | ships |
| `external/SDL_image/external/libwebp` | libwebp (Google), vendored by SDL_image | 1.3.2 | BSD 3-Clause | `external/SDL_image/external/libwebp/COPYING` | ships on desktop (`SDLIMAGE_WEBP`, off on the web) |
| `external/SDL_image/external/libtiff` | libtiff, vendored by SDL_image | 4.6.0 | libtiff licence (BSD-like) | `external/SDL_image/external/libtiff/LICENSE.md` | ships on desktop where no system backend reads TIFF (Windows, Linux) |
| `external/Vulkan-Headers` | Vulkan headers (Khronos) | 1.4.344 | Apache 2.0 or MIT | `external/Vulkan-Headers/LICENSE.md` | compiled in (headers only) |
| `external/Vulkan-Loader` | Vulkan loader binaries (Khronos / LunarG SDK) | macOS `libvulkan.1.dylib`: 1.4.363 (LunarG Vulkan SDK 1.4.363.0); Windows `vulkan-1.dll`: from the Vulkan SDK of the build machine | Apache 2.0 | `external/Vulkan-Loader/LICENSE.txt` | ships next to the executable with the Vulkan renderer |
| `external/Vulkan-Loader` | Parts of the Vulkan loader: cJSON 1.7.18 (Dave Gamble and cJSON contributors), the loader's JSON reader (Khronos, Valve, LunarG), dirent for Windows (Kevlin Henney) | those of the loader 1.4.363 | MIT; HPND (Kevlin Henney) for the Windows directory reader | `external/Vulkan-Loader/LICENSE-parts.txt` | ships inside the loader |
| `external/libvterm` | libvterm (Paul Evans) | 0.3.3 | MIT | `external/libvterm/LICENSE` | ships with the editor (the chat windows; a build without the editor has none) |
| `external/googletest` | GoogleTest | 1.17.0 | BSD 3-Clause | `external/googletest/LICENSE` | build only (tests) |

## Web builds

What the Emscripten SDK puts into a page besides the code built from this tree. The SDK is not in the tree (`CI/scripts/setup_emsdk.py`
installs it once per machine), so the path is the folder of the committed copies of its licence texts (`web/licenses/README.md`).

| Path | Component | Version | Licence | Licence file | In a game |
|------|-----------|---------|---------|--------------|-----------|
| `web/licenses` | Emscripten runtime (Emscripten authors): the JavaScript runtime of the page and Emscripten's own system libraries (OpenGL ES over WebGL, HTML5, sockets, threads, WebSocket, IDBFS, stubs) | emsdk 4.0.23 | MIT or University of Illinois NCSA | `web/licenses/Emscripten-LICENSE.txt` | ships on the web |
| `web/licenses` | musl libc (Rich Felker and contributors), the C library as Emscripten builds it | 1.2.5 (emsdk 4.0.23) | MIT, with parts under other permissive terms | `web/licenses/musl-COPYRIGHT.txt` | ships on the web |
| `web/licenses` | LLVM runtime libraries: libc++, libc++abi and compiler-rt (the LLVM Project), with the llvm-libc headers libc++ uses | emsdk 4.0.23 | Apache 2.0 with LLVM Exceptions | `web/licenses/LLVM-LICENSE.txt` | ships on the web |
| `web/licenses` | dlmalloc (Doug Lea), the memory allocator | 2.8.6 (emsdk 4.0.23) | public domain (CC0) | `web/licenses/dlmalloc-LICENSE.txt` | ships on the web |
| `web/licenses` | emdawnwebgpu (the Dawn and Tint Authors), the port of `<webgpu/webgpu.h>` that emcc of emsdk 4.0.23 downloads at the first web build (`--use-port=emdawnwebgpu`) | v20251002.162335 | BSD 3-Clause in part, the rest under Emscripten's licence (MIT or University of Illinois NCSA, the row of the Emscripten runtime) | `web/licenses/emdawnwebgpu-LICENSE.txt` | ships on the web |

## Android builds

What an APK holds from the NDK and from SDL's Android template. This section is prose, not a table: nothing in it goes into a notices
file. `<ndk>` is the NDK of the build (`mobile/CLAUDE.md`, "Build", says how it is found) and `<host>` its folder for
the machine that builds (`darwin-x86_64`, `linux-x86_64`, `windows-x86_64`).

From the NDK, linked into the libraries of the APK (the app's `lib<App>.so`, `libSDL3.so` and `libSDL3_image.so`):

- The LLVM runtime, in `lib<App>.so` and `libSDL3.so`, each holding the parts it uses: libc++ (the preset `android` links it
  statically, `c++_static`), libc++abi, libunwind and compiler-rt's builtins. Apache 2.0 with LLVM Exceptions; text:
  `<ndk>/toolchains/llvm/prebuilt/<host>/NOTICE`.
- bionic's start and end objects of a shared library, `crtbegin_so.o` and `crtend_so.o`, in all three. Their licence texts are in
  `<ndk>/toolchains/llvm/prebuilt/<host>/sysroot/NOTICE`.

SDL's build also compiles the NDK's cpufeatures into `libSDL3.so`'s link, where nothing references it under the engine's presets. The
linker of `android-release` and `android-release-stats` drops it; the NDK does not ask a debug link to drop unused code, so an
`android-debug` APK holds it in `libSDL3.so`. Its licence texts are the header of `<ndk>/sources/android/cpufeatures/cpu-features.c`
(BSD-style, asks for the notice with binary distributions) and `<ndk>/sources/android/cpufeatures/NOTICE` (Apache 2.0).

The system libraries that the APK's libraries load (libc, libm, libdl, liblog, libandroid, OpenGL ES, OpenSL ES) belong to the phone and
are not in the APK.

From SDL's Android template (`external/SDL/android-project`): the Java sources of `app/src/main/java/org/libsdl/app/`, compiled into
`classes.dex`, and the resources of `app/src/main/res/`, among them the launcher icon `mipmap-*/ic_launcher.png`, which is SDL's logo. They
have no licence header or file of their own: they are part of SDL, under `external/SDL/LICENSE.txt`, so SDL's row covers them and its
text is in the APK's notices file.

That file lies in the APK as `assets/THIRD_PARTY_NOTICES.txt`. No screen of the engine shows it (`unzip -p <apk>
assets/THIRD_PARTY_NOTICES.txt` reads it out of the package), and the engine's build appends the NDK's pieces above to it, whatever the app
(`be_add_third_party_notices`, `tools/mobile/android_notices.py`): the texts of the files named here, cpufeatures for a Debug build only, and a missing file
fails the build. An app does nothing for them.

## System libraries of the room server

The module `RoomStore` links the **SQLite** library of the system it is built on (public domain), when CMake finds one: the macOS SDK has it. A build with `ENGINE_WITH_POSTGRES` (the Linux image of a room server) also links the system's **libpq**, the client library of PostgreSQL (PostgreSQL Licence). Nothing of either is vendored, so they have no row above, and no app client links them: only a room server, its store check and the engine's tests do. The image of `tools/rooms/` installs both as Debian packages, with the libraries those depend on, under their own licences (`/usr/share/doc/*/copyright` in the image). What these tables list goes with a server as with any headless program (`be_add_headless_executable`): into `<target>.notices.txt` next to it, which the image holds as `/app/THIRD_PARTY_NOTICES.txt`.

## Fonts

| Path | Font | Version | Licence | Licence file | In a game |
|------|------|---------|---------|--------------|-----------|
| `assets/fonts/Inter-Regular.ttf` | Inter (The Inter Project Authors) | 4.001 | SIL OFL 1.1 | `assets/fonts/Inter-OFL.txt` | ships |
| `assets/fonts/Inter-SemiBold.ttf` | Inter SemiBold (The Inter Project Authors) | 4.001 | SIL OFL 1.1 | `assets/fonts/Inter-OFL.txt` | ships |
| `assets/fonts/JetBrainsMono-Regular.ttf` | JetBrains Mono | 2.304 | SIL OFL 1.1 | `assets/fonts/JetBrainsMono-OFL.txt` | ships |
| `assets/fonts/PT_Sans-Web-Regular.ttf` | PT Sans (ParaType), Reserved Font Name "PT Sans" | 2.003W | SIL OFL 1.1 | `assets/fonts/PT_Sans-OFL.txt` | ships |
| `assets/fonts/PT_Sans-Web-Bold.ttf` | PT Sans Bold (ParaType) | 2.003W | SIL OFL 1.1 | `assets/fonts/PT_Sans-OFL.txt` | ships |
| `assets/fonts/RussoOne-Regular.ttf` | Russo One (Jovanny Lemonad), Reserved Font Name "Russo" | 1.001 | SIL OFL 1.1 | `assets/fonts/RussoOne-OFL.txt` | ships |
| `assets/fonts/lucide.ttf` | Lucide icons (lucide-font) | 1.17.0 | ISC (parts from Feather: MIT) | `assets/fonts/Lucide-LICENSE.txt` | ships |

The OFL lets a font be bundled and shipped with any software, not sold on its own; a font changed under a Reserved Font Name must be
renamed.

## Generated content

The art generation tools (`tools/artgen/`) ship nothing: ComfyUI and its models stay on the generator's machine, pinned with their licences
in `tools/artgen/comfyui/manifest.json`. What they make can go into an app, under the licence of the model that made it: the image
models allow commercial use of their output; **Stable Audio Open 1.0** (the sound effects) is under the Stability AI Community License,
which allows commercial use only while the business makes under USD 1M a year (above it, Stability's Enterprise licence). The style
reference (`install --style`) adds the IP-Adapter model (Apache 2.0) and its CLIP vision model (MIT), and the custom node
`ComfyUI_IPAdapter_plus` (GPL-3.0): ComfyUI, itself GPL-3.0, loads it from its own `custom_nodes/` folder after a `git` fetch at a pinned
commit; it is never linked, copied into this repository or shipped. The structure reference (`install --structure`) adds the canny ControlNet for SDXL (xinsir, Apache 2.0), a model file the owner downloads and ComfyUI's own nodes run: it is never copied into this repository or shipped. The 3D models (`install --model`, the Windows PC only) are TRELLIS.2 (Microsoft, MIT) and its image encoder DINOv3 ViT-L (Meta, DINOv3 License: commercial use allowed and nothing on outputs; no use for weapons or end uses barred by trade controls), run by ComfyUI's own nodes; the DINOv3 text (`tools/artgen/comfyui/licences/DINOv3-LICENSE.md`) is copied beside the weights by the installer, and no weights are copied into this repository or shipped. The provenance file next to every generated asset names its model.

A model somebody else made (`artgen.py stock`) gets its row in the app's own `THIRD_PARTY_NOTICES.md`, written by the editor's Accept, not in this file; the release build reads the app's file from the next `cmake --preset` after it first appears.

## Open points for the owner

- **The Windows Vulkan loader**: the SDK version of the vendored `vulkan-1.lib` is unknown (`external/Vulkan-Loader/README.md`,
  "Versions and licence"), and a Windows release should check that the loader of its `vulkan-1.dll` matches the parts listed in
  `external/Vulkan-Loader/LICENSE-parts.txt`.
- **SDL's `src/hidapi`** has three licence files (`LICENSE-bsd.txt`, `LICENSE-gpl3.txt`, `LICENSE-orig.txt`): it is used under BSD,
  as SDL does; nothing of the GPL option applies.
- **{fmt}'s exception** lets a binary go without its notice; it is carried anyway with the others.
