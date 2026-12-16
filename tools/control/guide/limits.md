# What this server cannot do

When the person asks for one of these, say so and say what they do themselves. Do not look for another tool that might do it.

## Files, scenes and projects
<!-- keywords: cannot, limits, new scene, open scene, import, new file, project, quit -->

- No new scene and no Open Scene: the editor has no such row (`editor_commands(query="new")`). You edit the scene that is active, and doc_list names the other files you can open; no tool lists the scenes of the game. Ask the person to open the scene.
- No import of a file into the assets, so no picture or sound of your own: ask the person to add the file to the project, then use its path.
- No creating a screen, a node file or a config from nothing: doc_open edits only a file that exists. Make the nodes of the scene instead, or ask the person to create the file.
- No new project, no quitting the editor and no opening another project: those rows are the person's.
- The manifest is a document (`doc_open(path="project.xml")`, topic `format`): its name, start scene and description, not the stamped versions, and not under `--content-overlay`. A bindings document that exists takes rules (topic `bindings`); none creates one, but you can point a `BindingsComponent` at it.

## The running game
<!-- keywords: click, type, press, play, cannot click, game input, hear, sound -->

- You can play(), step(), ui_tree(), screenshot() and log_since(): you see the game and its log. You cannot click or type into the running game, or press a key: say what the person should press, and read the effect after they did.
- You cannot hear a sound: say which clip, bus and action you set and ask the person to listen.

## Making and changing things
<!-- keywords: generate art, picture, new component, action, game state, c++, script input -->

- No tool generates a picture or a sound. The Generate panel's rows (`editor_commands(group="artgen")`) work through a service the person sets up; ask the person whether to use it.
- No new component type, action or game state for a client: that is C++. A data-only game gets its rules from bindings and scripts, a C++ game from its own code (topic `start`, recipe "Which game is open").
- A script hears no key, swipe or gamepad: use a button (`UIInputClicker`) or a node with a `ClickableComponent`, which send an action.
