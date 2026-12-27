# Run the demo

You will run the engine's demo, open its editor, change one thing, save, and look at what the save wrote to disk. It takes about ten minutes once the build is done.

You need the build from the [README](../../README.md#build-it): after `cmake --build --preset macos-debug` the demo is a program in `build/macos-debug/bin/`. On Windows the same program is `build\windows-clang-debug\bin\BagiDemo.exe`, and the commands below change in the same way as in the README.

## 1. Start the app

Type this in the root of the repository:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo
```

A window opens on the **showcase**, the scene the demo made to look good: four people play mahjong at a table under one lamp in a dim room, one on a phone and two sharing a hookah, while the camera circles the table. The room is 3D, so a window with a GPU draws it; a headless app does not ([Physics](physics.md#what-a-scene-shows-on-a-screen-with-no-3d)). The dropdown at the top left switches between the showcase and the other scenes of the demo: the catalog of the engine's components, the one the rest of this page uses; a board of tiles and pieces; a field of 2D physics with obstacles and a turning windmill, where a click pours balls; a field of 3D physics with a terrain, where a click pours balls, crates, capsules and crystals ([Physics](physics.md)); and the scenes of the stress program.

The rest of this page works on the catalog. Choose it in the dropdown, or start the demo on it with `--catalog`:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog
```

It shows a title, a few sprites, two particle emitters, three shapes that move and a small panel at the top right:

![BagiDemo --catalog in Play mode: a dark scene with a title, sprites, particles and a Controls panel](img/demo-game.png)

Try the panel. The field at the top takes a name: click it and type. `Burst` fires the second emitter once. `Animate` stops and starts the moving shapes. The `Emission` slider changes how many sparks the first emitter makes each second. The panel is part of the scene, not part of the window, so it is drawn by the engine in the same way as everything else.

`Feedback` and `Privacy` report back to the makers of the app. Unless the build was given a server's address, they do nothing until you start the demo with a folder for it, `--telemetry=<folder>`, and nothing is sent anywhere: the demo keeps it in the folder ([What an app sends to its makers](telemetry.md)). With the folder the demo asks whether it may, `Feedback` opens a form for a message and `Privacy` the screen where you take your answer back.

Close the window to quit.

## 2. Open the editor

The same program has an editor in it. Start it in the editor from the first frame, on the catalog (the editor saves the scene it opened on, and the steps below are about the catalog's nodes):

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --editor --catalog
```

Or press `Ctrl+Shift+E` in a running app to switch between the app and the editor. The app you switch from keeps playing in the editor: press **Stop** in the toolbar to get the scene back as it was loaded. (A debug build has the editor. A release build may not: then `--editor` starts the app and writes one warning to the log.)

The editor starts with the Viewport and a column for chats. Press the **Scene** tab at the left edge: the Scene Editor opens.

![The editor: on the left the Scene Editor with the hierarchy over the inspector of the node Title, in the middle the viewport with the scene](img/demo-editor.png)

The three parts you need now:

- **Hierarchy** (on the left, in the Scene Editor): the tree of the scene. `Root` is the top of it, and under it are the groups of the demo: `Background`, `Text`, `Sprites` and so on.
- **Viewport** (middle): the scene as the app draws it. An editor starts with the app stopped, so the shapes stand still and there are no sparks. **Play** in the toolbar runs the app there, and **Stop** brings the scene back as it was.
- **Inspector** (under the hierarchy): the fields of the picked node. Drag the border between the two to change their heights.

## 3. Pick a node and change a field

1. In the hierarchy open `Text` (the arrow on its left) and click `Title`.
2. The inspector shows the node's name, its layer and its components. A component is a block of data on the node: `TransformComponent` says where the node is, `RectComponent` how big its box is, `TextComponent` what it writes. Click the arrow of `TextComponent` to open it.
3. Click the field `text`, select what is in it, type `Hello, scene` and press Enter.

The title in the viewport changes at once. Nothing is on disk yet: the change lives in the running program only. If you quit now, it is gone.

## 4. Save

Click `Save` at the top left of the Scene Editor tab. A note "Scene saved" appears at the bottom right. Hover the button to read what it does: it writes the active scene back to its config file.

The scene is in the file `tools/demo/config/SceneConfig.xml`, because `BagiDemo` is a small app whose own files are in `tools/demo/`. Save edits the scene `DemoScene` in that file (the showcase is another scene of the same file) and leaves the rest of the file as it was.

## 5. See what it changed

Git shows it:

<!-- command -->
```bash
git status --short
git diff
```

You will see one changed file, `tools/demo/config/SceneConfig.xml`, and one changed line in it: the one with the text you typed. Save does not write the scene anew. It edits what is in the file, and only where the scene in the editor differs from it, so:

- what you did not change stays as it was written: the order of the attributes, the comments, a value that equals the default of its field (such as `x="0"`);
- a field that you set back to its default leaves the file;
- what is new, such as a node or a component that you added, is written in a short form that leaves the defaults out;
- a sprite that you add with a sprite id is saved with the id alone, not with the texture file and the rectangle that the id stands for.

One more thing to know. What the app does to the scene never gets into the file. The tweens of the demo (`SlidingStar`, `TurningRing`, `BobbingArrow`) move their node by changing its position and its rotation, but only while the app plays. During Play the `Save` button is greyed out, and `Stop` puts every node back where it was, which also drops what you changed since Play.

To throw your change away:

<!-- command -->
```bash
git restore tools/demo/config/SceneConfig.xml
```

## 6. Edit without touching the repository

When you only want to try things, send the writes somewhere else. `--content-overlay` takes a folder; every file the editor saves goes into it instead of into the repository, and the program reads it back next time, so your change is still there:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --editor --catalog --content-overlay=$HOME/bagi-scratch
```

After a Save, the scene is in `$HOME/bagi-scratch/config/SceneConfig.xml`, and `git status` shows nothing. Delete the folder to start again from the demo as it is.

## What you did

You ran an app, switched to the editor, changed data on a node, and saved it as XML. The scene is a tree of nodes, a node holds components, and a component is plain data in a file; the editor and the file are two views of the same thing.

Next: [Your first scene](first-scene.md) writes such a file by hand.
