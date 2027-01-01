# BagiEngine guide

A guide for a person who is new to the engine. Each page is one task, done from start to end, with the commands you type and what you should see. The [README of the repository](../../README.md) says what the engine is and how to build it; start there if you have not built it yet.

## How to read a page

- Every page is a task. Do the steps in order; each step says why it is there.
- A code or XML block is an excerpt of a real file of the repository, and the line under it names the file. So it is the same text the engine runs, and it stays right when the file changes. A block with `...` on a line of its own leaves lines out. What is not an excerpt (what a command printed on the writer's machine, a sketch made up for the page, a line shown as the wrong way) is introduced as that in the text before it.
- A page that edits files keeps them in an example folder, `docs/guide/examples/<page>/`, laid out like an app's content. You copy it into a folder of your own, so the repository stays as it is.
- A block of shell commands is meant to be typed as it stands, from the root of the repository, unless the text before it says it is only shown.
- The pictures are taken by the engine itself, from a running app, not drawn.
- The pages of the engine's own contracts live next to the code, in the `CLAUDE.md` files. They are written for coding agents, and they are the place to look up an exact rule.

## Pages

1. [Run the demo](run-the-demo.md): build once, run `BagiDemo`, open the editor, change a field, save, and see what changed on disk.
2. [Your first scene](first-scene.md): write a scene file by hand, a background, a title and a sprite, and see it in the editor.
3. [A UI screen](ui-screen.md): a settings screen in HTML and CSS on the engine's own canvas, with strings and themes, checked on a phone-shaped window.
4. [A prefab and its overrides](prefab.md): write a node once as a node file, use it three times with their own changes, see and take back those changes in the editor, and see Save write back only what differs.
5. [A tween and a timeline](tween-and-timeline.md): make three nodes move from data, change the curve and the delay, then read the C++ that starts a run and a timeline that fades, moves and calls back.
6. [Config and reflection](config-and-reflection.md): follow one field from its C++ class to the file, the inspector and the control API, write a config file of your own, change one while the app runs, and make configs from the sheets of a spreadsheet.
7. [Input actions](input-actions.md): make a click, a key and a gamepad button send a named action and an emitter listen for it with no C++, then read the C++ that listens and press the pad from a Python script.
8. [A save](save-game.md): give an app a state class, a schema and a slot on disk, read it back into a temporary, and see what a refused file does.
9. [The editor](editor.md): what each panel is for, one small task across four of them, the hotkeys, what a change does to the files, and how the editor differs in a browser.
10. [The web build](web-build.md): build the demo for a browser, serve it on your own machine, and see why the page needs two headers and what the single-thread build changes.
11. [The control API from Python](control-api.md): start the demo from a script, read and change a node, press a button, take a picture, then record the session as a scenario with a reference picture and see it fail.
12. [Test an app](test-an-app.md): read a test of the demo's scene and break it on purpose, then the smoke of the real program and a scenario file with a reference picture, and how `ctest` runs them.
13. [Ask for a change](ask-for-a-change.md): file a request for the engine as an entry of the todo store, write it so an agent can take it, and see what the loop leaves to you.
14. [The todo loop](todo-loop.md): the roles of the loop and what each leaves behind, the life of an entry, big entries and workers, when it stops, and what is only yours: the review, the merge and the push.
15. [The skills](skills.md): what a skill is and how you start one, and a map of the engine's skills by what you want done, one line and a link each.
16. [What to review in an agent's work](review-agent-work.md): where a finished branch waits, the order to read in, the review report line by line, the decisions list, the red flags, and how to merge, send back or leave it.
17. [The C++ rules](cpp-rules.md): the rules a C++ file of the engine follows, each with its reason and the code that obeys it, and where your Python goes next to the C++.
18. [Where the data lives](where-the-data-lives.md): where each kind of file is, which file wins when two have the same name, how to change data without code, how a mistake in a file shows, and what the cook does for a release.
19. [A tutorial](tutorial.md): play the demo's tour, read the steps that describe it, put its screen on a scene, write the C++ that answers for the app, keep the progress, and play the tour from a Python script.
20. [A board](board.md): play the demo's board of tiles and pieces, read the zones, the node files and the view an app publishes, wire the pointer in data, write a layout of your own, and see what an app does to move onto it.
21. [An animated 3D model](animated-model.md): take a character from a `.glb` file, look at it in the editor, make it walk and wave in a 3D scene, send an event at each step, and answer a click in C++.
22. [Physics](physics.md): run the demo's 2D and 3D physics scenes, pour objects with a click and with the control API, read a ball as a body and a collider, make a hull and a mesh collider from a model, and read what the world did.
23. [Animation clips](animation-clips.md): make a badge pulse from a file of tracks, with an event, a clip inside a clip, a particle effect and a sound on the same line of time, and see what a mistyped path leaves in the log.
24. [Connect your coding agent](agent-setup.md): give Claude Code, opencode or Cursor the engine's MCP server, and ask the agent for a small app.
25. [The editor as one download](editor-app.md): package the editor as one zip for a Mac or Windows, open it on another computer, make a project and connect an agent, with no build there.
26. [A 2D skeleton](skeleton.md): play a puppet of parts that walks and waves, put a skin on it, hear its steps and switch its clip on a click, and bring a character of your own from Spine or Blender.
27. [What the agent can change in your files](agent-edits-files.md): add an element to a screen, a string, a font face, a logger sink, a sprite and a component to a node file as documents, see and undo each step, and which way each file is edited.
28. [The sky, the light and the fog](environment-lighting.md): run the demo's 3D scene with its sky, read the one node that makes it, change the sky, its turn and the fog in the editor, cook a sky of your own, and blend two skies into a dusk.
29. [A level from Blender](blender-level.md): lay a level out from repeating pieces, export each piece once with a layout of their places, import it into a scene, and import it again after you moved things.
30. [Plants in the wind](vegetation.md): build a field of plants that sway and let the sun through their leaves, make such a plant in Blender, add the wind, keep the stones still, and grow a field in your own app.
31. [Decals](decals.md): lay a mark on the floor or a wall of a 3D scene, say what takes it, order two that overlap, and fade it by angle and by distance.
32. [Reflections](screen-reflections.md): turn on screen-space reflections, make a road or a floor smooth enough to show what is around it, tune it and know what it cannot show.
33. [Playtest scenarios](playtest-scenarios.md): write down a play and what it has to show, run it from the editor's panel, and read which step failed.
34. [What an app sends to its makers](telemetry.md): what is collected and what never is, how a player says no and asks for deletion, and how an app switches it on.
35. [A calculation sheet](calculation-sheet.md): write the inputs and formulas of a design with units and limits, read the values, see a wrong unit refused, and change a number with no build.

## Where to start

**You make scenes and screens (a designer, an artist).** Start with "Run the demo", then "Your first scene", "A UI screen", "A prefab and its overrides", "A tween and a timeline", "Animation clips", "Config and reflection", "Input actions", "The editor" and "Where the data lives", "An animated 3D model" when your app has 3D characters, "A 2D skeleton" when it has 2D ones made of parts, and "Physics" when things should fall and bump, and "The sky, the light and the fog" when it is a 3D scene, with "A level from Blender" when you lay it out there and "Plants in the wind" when it has grass or trees, and "Decals" for road markings, stains and signs, "Reflections" for wet roads and polished floors, and "Playtest scenarios" to check that the game still plays. "A calculation sheet" is for the numbers of a design that must add up in their units.

**You write Python (tools, bots, tests).** "Run the demo" shows the app you will drive, then "The C++ rules" for the code you will read next to it, then "Config and reflection", "Input actions", "The control API from Python" and "Test an app", and "Where the data lives" when you touch content.

**You work with coding agents.** "Run the demo", "Your first scene", "A UI screen", "A prefab and its overrides", "A tween and a timeline", "Config and reflection", "Input actions", "A save", "The editor" and "The web build" show what an agent changes when it edits content or adds a component; "Connect your coding agent" sets up the server an agent drives an app through, "What the agent can change in your files" shows its edits of screens, strings and node files, "The control API from Python" shows the same calls from a script, and "Test an app" shows the tests it runs. Then "Ask for a change", "The todo loop", "The skills" and "What to review in an agent's work" show how you work with the agent itself. "The C++ rules" explains the code an agent writes.

## What you can rely on

Before you build on a part of the engine, look up whether it is stable, experimental or internal. [Compatibility](compatibility.md) lists the parts, what a release may change in each, how long a deprecated name lives and which platforms are supported.

## An app of your own

The engine knows no app. An app is a repository of its own that carries the engine as a submodule: see [NEW_APP.md](../../NEW_APP.md). The pages here use the engine's own demo, `BagiDemo`, so nothing needs an app repository. The demo opens on a showcase scene; a page that works on the demo's catalog scene, or on a scene file of its own in an overlay, starts it with `--catalog` ([Run the demo](run-the-demo.md)).
