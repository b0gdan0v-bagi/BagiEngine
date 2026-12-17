# Audio: a sound on an action

## A sound on an action
<!-- keywords: sound, audio, AudioSourceComponent, playAction, click sound, bus, volume -->

An `AudioSourceComponent` plays one clip.

- `clip`: the path of a `.wav` or `.ogg` file that already exists below `assets/`, written `<folder>/<name>.wav`. A server with no import tool takes a path the person gives or one another `AudioSourceComponent` of the scene holds (scene_get); the editor's own server imports a file of this machine (topic `content`). content_validate answers `the Sound file '<path>' does not exist` for a wrong one.
- `bus`: `Sfx` (default), `Music` or `Ui`. `volume`: 0 to 1, a number outside is `out_of_range`.
- `playOnStart` (default false): true plays it once when its scene starts.
- `playAction`: an action name. A `ClickableComponent` (`actionName`, on a node with a `RectComponent` box) or a `UIInputClicker` (`action`) that emits the same name makes the sound play; a second press starts another voice over the first.
- A clip can also play a sound at a time of its own: a `Sound` sub-track of `AnimationPlayerComponent`'s clip (topic `animation`).

Calls: scene_add_component(component="AudioSourceComponent"), then scene_set for `clip`, `playAction` and the rest. A new action name goes in while the editor is in the Editor run mode (`status.runMode`).

You cannot hear it. Say which clip, bus and action you set, and ask the person to press the button and listen. A file that does not decode is a log error such as `AudioClipLoader: cannot open '<path>'`.
