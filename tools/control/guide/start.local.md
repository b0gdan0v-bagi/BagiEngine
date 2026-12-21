## A new app

A small app without C++: guide("project") has the steps, from an empty folder to playing it.

## Rules that compute

A score earned in play, turns, an opponent: a Luau script on a node computes it. guide("scripts") says how a script runs and how to test one, and `script_guide()` lists what the scripts of the running app can reach.

## Starting an app

- launch_app(preset=..., app=...), or launch_app(exe=...) with the path of a built program, starts it headless on the manual clock: game time stands still until step.
- launch_app(..., editor=True) opens the editor on the app's scenes, which is where content is changed. play() runs the app there and stop() brings the scene back. `BagiPlayer` starts in its editor either way.
- connect(port=...) reaches a program that a person started with `--control`.
- quit() when you are done.
