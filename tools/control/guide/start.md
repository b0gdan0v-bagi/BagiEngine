# BagiEngine

BagiEngine is a C++ game engine built on a scene graph. You work on a game through the tools of this server, which talk to the running program over its control API. You need no file of the engine's source.

## The model
<!-- keywords: scene, node, component, content files, what is a game -->

- A game has scenes. A scene is a tree of nodes; a node has a name, a draw layer, child nodes and components.
- A component is a typed set of fields that gives its node a position, a size, a picture, a UI canvas, a physics body, a sound, an animation. list_types(base="IComponent", creatable=True) names them, describe_type(name) says what one holds.
- Scenes, node files, screens, configs and the sprite library are content files of the game. Change them with the content tools, never by writing their XML by hand; a bindings document takes its rules through doc_list_insert (topic `bindings`), the strings (`UIStrings.xml` of the game), the fonts (`config/TextConfig.xml`) and the manifest (`project.xml`) are documents too: doc_open them (topic `content`).

## Two kinds of game
<!-- keywords: data-only game, C++ game, BagiPlayer, what data cannot do -->

- A data-only game is a project folder (a manifest, scenes, bindings, pictures, sounds) that the generic program `BagiPlayer` runs: no C++.
- A C++ game is its own program with its own components, rules, state and actions.

What data has: the components and their fields, UI, physics, animation and sound, and bindings that call methods when events happen. It cannot add a component type, or actions and state for a client. Rules that compute something (a score earned in play, turns, an opponent) are Luau scripts that a `ScriptComponent` runs: write them only where this server has the script tools (their names start with `script_`), else say so to the person.

## How to work
<!-- keywords: first steps, how to start, order of work, save, refused call -->

1. Look at what is there: scene_tree() for the nodes of the scene.
2. Read the type of what you are about to write: describe_type(name). Do not guess a type, a field or a value.
3. Change it, check it with content_validate, then save (scene_save, doc_save). Nothing is on disk before the save.
4. A refused call answers `code: message` and changes nothing. Read the message and correct the call; guide("errors") lists the codes.
