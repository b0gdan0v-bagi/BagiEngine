# BagiEngine

[![macOS](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/macos.yml/badge.svg?branch=main)](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/macos.yml)
[![Windows](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/windows.yml/badge.svg?branch=main)](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/windows.yml)

An engine for apps and games in C++23, built on a scene graph of nodes and components. It runs on SDL3, on desktop and in the browser (Emscripten). It draws 2D and 3D with a Vulkan, SDL GPU or WebGL 2 renderer, and 2D with SDL's own renderer.

**[Try the demo in your browser](https://engine.bagiz.dev/demo/).** The pictures show the demo's opening scene and the editor:

![The demo's opening 3D scene: four players at a mahjong table in a dim room under a lamp](docs/guide/img/readme-demo.png)

![The editor: the hierarchy and the inspector of a title node on the left, the demo scene in the viewport, the sprite library on the right](docs/guide/img/demo-editor.png)

## Quick start

### In the browser

The demo at https://engine.bagiz.dev/demo/ opens in the editor, with nothing to install.

### Build it

You need CMake 3.31 or newer, Ninja, Clang, Git, Python 3 with Jinja2 (the reflection code is generated at configure) and `glslc`, `slangc` and `spirv-cross` from the Vulkan SDK 1.4.363.0 or newer (an older `slangc` writes a shader reflection the cook cannot read), in `VULKAN_SDK` (its installer sets it) or on the `PATH`. On Windows also the MSVC libraries and the Windows SDK: the Visual Studio Build Tools with the C++ workload, no IDE (`winget install Microsoft.VisualStudio.2022.BuildTools --override "--passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"`).

```bash
git clone --recurse-submodules https://github.com/b0gdan0v-bagi/BagiEngine.git
cd BagiEngine
```

After a plain clone run `git submodule update --init --recursive`.

`CI/setup_venv.sh` (Windows: `CI\setup_venv.bat`) is the setup step (`!start.command` on macOS, `!start.cmd` on Windows: a double click in Finder or Explorer runs it and keeps the window open; on Linux run `!start.command` or `CI/setup_venv.sh` from a terminal): it makes `.venv` (with `uv`, or with Python's own `venv` without it), installs what `CI/` and `tools/` need (Jinja2 for the reflection generator among it), which configure then uses on its own, and offers the todo sign-in (`--no-login` skips it). To build only, `python3 -m pip install jinja2` is enough.

macOS:

```bash
cmake --preset macos-debug
cmake --build --preset macos-debug
build/macos-debug/bin/BagiDemo              # the showcase
build/macos-debug/bin/BagiDemo --catalog    # the demo scene of the components
build/macos-debug/bin/BagiDemo --editor     # the editor on the showcase
```

Windows, from the repository root, in any shell or with the CMake Tools of VS Code (`CI/BagiEngine.code-workspace`):

```bat
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
build\windows-clang-debug\bin\BagiDemo.exe
```

Tests: `ctest --preset macos-debug` (or `windows-clang-debug`). Every preset: `cmake --list-presets`. The browser build has [a page of its own](docs/guide/web-build.md).

### An app of your own

```bash
python3 tools/newapp/new_app.py <folder>        # Windows: python tools\newapp\new_app.py <folder>
```

It asks for the app's name, licence and copyright holder, and writes a running app in a git repository of its own, with the engine as the submodule `engine/`: a scene with a sprite and a button, a component and its test. It commits and pushes nothing. It needs Python 3.10 or newer ([NEW_APP.md](NEW_APP.md)).

## What it has

A part marked experimental may change in any release ([Compatibility](#compatibility)).

- **A scene graph with components.** A scene is a tree of nodes with components, loaded from an XML file that the editor writes back, and a node written once can be used many times with its own changes ([Your first scene](docs/guide/first-scene.md), [A prefab](docs/guide/prefab.md)).
- **Its own in-app UI**, adaptive to the window size, the aspect and the safe area, with screens in XML or in HTML and CSS, and a validator that checks a screen on a matrix of devices ([A UI screen](docs/guide/ui-screen.md)).
- **An editor** on desktop, in the browser and in an Android APK (experimental, as Android is). It can also be packed as [one download](docs/guide/editor-app.md) for macOS ([The editor](docs/guide/editor.md)).
- **Physics in 2D and 3D** (experimental), Box2D and Jolt behind the same components ([Physics](docs/guide/physics.md)).
- **3D models and skeletal animation** from `.glb` files (experimental, [An animated 3D model](docs/guide/animated-model.md)).
- **2D skeletons** of parts, with converters from Spine and glTF (experimental, [A 2D skeleton](docs/guide/skeleton.md)).
- **Luau scripts** as components (experimental). In the editor or a debug build on desktop, a changed script is read again while the app runs.
- **Tweens and timelines** ([A tween and a timeline](docs/guide/tween-and-timeline.md)) and **animation clips** (experimental, [Animation clips](docs/guide/animation-clips.md)).
- **Particles** in 2D and 3D, **audio** (WAV, Ogg, FLAC) and **saves** ([A save](docs/guide/save-game.md)).
- **Boards** of tiles and pieces assembled from data (experimental, [A board](docs/guide/board.md)).
- **Reflection and hot reload.** Marking a class and its fields generates their serialization. In the editor or a debug build on desktop, a changed config file is read again while the app runs ([Config and reflection](docs/guide/config-and-reflection.md)).
- **Art generation** (experimental) from the editor or a coding agent: images, sounds and 3D models with a ComfyUI install of your own, or images with a paid Gemini account.
- **Android** (experimental): an app is built into an APK.
- **Online rooms** with a headless room server over WebSocket.
- **A control API** over WebSocket, to drive a running app from [Python](docs/guide/control-api.md) or from a [coding agent](docs/guide/agent-setup.md) through an MCP server. Its editor methods and the MCP tools are experimental.

## Principles

- **Zero allocations in a steady frame.** A phone and the browser pay for every allocation in frame time and battery, so a frame in which nothing changed is meant to make nothing new, and the profiler counts allocations.
- **The engine knows no app.** An app is a repository of its own that carries the engine as the submodule `engine/`.
- **Data apart from code.** Scenes, UI, text and settings are XML under `config/` and `assets/`, an app's file of the same name wins, and a release build reads cooked `.bin` files ([Where the data lives](docs/guide/where-the-data-lives.md)).
- **Content has a version.** A change of what a content file may say comes with a migration step that brings an app's files up to date.
- **What an app reflects is reachable from outside.** Reflected fields and methods are read, written and called over the control API with no glue code, and the UI is driven by real clicks.
- **Headless and deterministic.** The app and the editor run with no window, on a clock that moves only when told to, at any window size, density and safe area. The headless renderer draws 2D and UI; 3D pictures need the GPU (`--hidden-window`).
- **Data errors are visible.** An unknown key, a missing required field or a value out of range in a config is a warning in the log (an error with `--strict-config`), and the release cook fails on it.

## Compatibility

From 1.0.0, what [the compatibility page](docs/guide/compatibility.md) calls stable changes only in a major release, and what it calls experimental may change in any release. Content of an older release keeps opening, and saves load within one major release. 1.0 targets macOS (Apple Silicon), Windows x64 and the web; the page lists the other platforms.

## More

- A guide for people, one task per page: [docs/guide/README.md](docs/guide/README.md).
- A new app, step by step: [NEW_APP.md](NEW_APP.md).
- Changes: [CHANGELOG.md](CHANGELOG.md).

## Licence

Beerware ([LICENSE](LICENSE)). The libraries it carries are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

For coding agents, the architecture and the contracts of every module are in [CLAUDE.md](CLAUDE.md) and the `CLAUDE.md` files next to the code.
