# BagiEngine

[![macOS](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/macos.yml/badge.svg?branch=main)](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/macos.yml)
[![Windows](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/windows.yml/badge.svg?branch=main)](https://github.com/b0gdan0v-bagi/BagiEngine/actions/workflows/windows.yml)

An engine for apps and games in C++23, built on a scene graph of nodes and components. It runs on SDL3, on desktop and in the browser, and draws 2D and 3D with Vulkan, SDL GPU, WebGPU or WebGL 2.

**[Try the demo in your browser](https://engine.bagiz.dev/demo/)**: it opens in the editor, with nothing to install.

## Principles

- **Zero allocations in a steady frame.** A frame in which nothing changed makes nothing new, and the profiler counts allocations to prove it.
- **Everything is reachable from outside.** Reflected fields and methods are read, written and called over the control API with no glue code, and the UI is driven by real clicks. A test, a Python script and a coding agent all use the same door.
- **Agents work inside the editor.** A chat window of the editor runs Claude Code, OpenCode or Gemini CLI connected to the editor's MCP server. Its changes are steps of the undo history, and one button reverts them.
- **Headless and deterministic.** The app and the editor run with no window, on a clock that moves only when told to, at any window size, density and safe area.
- **The engine knows no app.** An app is a repository of its own that carries the engine as the submodule `engine/`.
- **Data apart from code.** Scenes, UI, text and settings are XML; an app's file of the same name wins, and a release build reads cooked binary files.
- **Content has a version.** A change of the content format comes with a migration step that brings an app's files up to date.
- **Data errors are visible.** An unknown key, a missing field or a value out of range is a warning in the log, and the release cook fails on it.

## What it has

- **A scene graph with components** and prefabs, loaded from XML that the editor writes back ([Your first scene](docs/guide/first-scene.md), [A prefab](docs/guide/prefab.md)).
- **An editor** on desktop and in the browser, with chats for coding agents ([The editor](docs/guide/editor.md), [Agent setup](docs/guide/agent-setup.md)).
- **A control API** over WebSocket, from [Python](docs/guide/control-api.md) or from a coding agent through an MCP server.
- **In-app UI** in XML or HTML and CSS, adaptive to the window, the aspect and the safe area, with a validator over a matrix of devices ([A UI screen](docs/guide/ui-screen.md)).
- **Physics in 2D and 3D**: Box2D and Jolt behind the same components ([Physics](docs/guide/physics.md)).
- **3D models and skeletal animation** from `.glb` ([An animated 3D model](docs/guide/animated-model.md)), **2D skeletons** with converters from Spine and glTF ([A 2D skeleton](docs/guide/skeleton.md)).
- **Luau scripts** as components, reloaded while the app runs.
- **Tweens, timelines and animation clips** ([A tween and a timeline](docs/guide/tween-and-timeline.md), [Animation clips](docs/guide/animation-clips.md)).
- **Particles, audio** (WAV, Ogg, FLAC) and **saves** ([A save](docs/guide/save-game.md)).
- **Boards** of tiles and pieces assembled from data ([A board](docs/guide/board.md)).
- **Reflection and hot reload**: a marked class gets its serialization generated, and a changed config is read again while the app runs ([Config and reflection](docs/guide/config-and-reflection.md)).
- **Online rooms** with a headless room server over WebSocket.

## Build it

You need CMake 3.31+, Ninja, Clang, Git, Python 3 and the Vulkan SDK 1.4.363.0+ (for `glslc`, `slangc` and `spirv-cross`). On Windows also the Visual Studio Build Tools with the C++ workload.

```bash
git clone --recurse-submodules https://github.com/b0gdan0v-bagi/BagiEngine.git
cd BagiEngine
CI/setup_venv.sh                     # Windows: CI\setup_venv.bat
```

macOS:

```bash
cmake --preset macos-debug
cmake --build --preset macos-debug
build/macos-debug/bin/BagiDemo            # the showcase
build/macos-debug/bin/BagiDemo --editor   # the editor on it
```

Windows: the preset `windows-clang-debug` and `build\windows-clang-debug\bin\BagiDemo.exe`.

Tests: `ctest --preset macos-debug`. Every preset: `cmake --list-presets`. The browser build: [a page of its own](docs/guide/web-build.md).

## An app of your own

```bash
python3 tools/newapp/new_app.py <folder>
```

It writes a running app in a git repository of its own, with the engine as the submodule `engine/`. Next steps: [NEW_APP.md](NEW_APP.md).

## More

- The guide, one task per page: [docs/guide/README.md](docs/guide/README.md).
- Changes: [CHANGELOG.md](CHANGELOG.md). Versions and what may change between them: [Compatibility](docs/guide/compatibility.md).
- For coding agents: [CLAUDE.md](CLAUDE.md) and the `CLAUDE.md` files next to the code.

## Licence

Beerware ([LICENSE](LICENSE)). The libraries it carries: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
