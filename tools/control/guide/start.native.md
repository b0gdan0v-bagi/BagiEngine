## This session
<!-- keywords: this session, editor running, what is open, selection, save only when asked -->

The editor is already running with the person's game open. Work on what is open: editor_state() says what is unsaved, scene_tree() shows the active scene, editor_selection() what the person means by "this". You can run the editor's own commands and play the game: read the topic `commands`. What each tool takes and answers is the topic `tools`; to find how to do something, search with howto(query) and read the hit with guide(topic, recipe). Save only when the person asks.

## Which game is open
<!-- keywords: game type, gameType, ProjectGame, data-only game, C++ game, which kind of game -->

A data-only game is the project folder BagiPlayer runs (type `ProjectGame`): `game.ShowScene` exists and its rules are bindings and scripts. Any other type is a C++ game: no `ShowScene`, and its rules are its own code, which you cannot change. While the game plays (play(), then step()) editor_state() answers `gameType`, its type; in the editing mode no game is active and it has none, but describe_type("ProjectGame") answers in a data-only game and is `unknown_type` in a C++ game. Before you promise a rule or a variable, look at which kind it is (topic `bindings`, recipe "Who sets a text variable"). A scene the editor makes (topic `scenes`) is a `<scene>` of `SceneConfig.xml`; `project.xml` lists no scenes. A C++ game loads the new scene at its next start and shows it only through code of its own that switches to the name; a data-only game shows it with `game.ShowSceneNamed` from a bindings document or a script.
