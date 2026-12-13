## A new game

A small game without C++: guide("project") has the steps, from an empty folder to playing it.

## Starting a game

- launch_game(preset=..., game=...), or launch_game(exe=...) with the path of a built program, starts it headless on the manual clock: game time stands still until step.
- launch_game(..., editor=True) opens the editor on the game's scenes, which is where content is changed. play() runs the game there and stop() brings the scene back. `BagiPlayer` starts in its editor either way.
- connect(port=...) reaches a program that a person started with `--control`.
- quit() when you are done.
