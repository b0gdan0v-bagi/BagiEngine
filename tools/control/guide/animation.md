# Animation: a clip on a node

## A clip on a node
<!-- keywords: animation, animate, clip, AnimationPlayerComponent, loop, playOnStart, speed -->

An `AnimationPlayerComponent` (list_types(base="IComponent", creatable=True) lists it) plays a clip on its own node and the nodes below it. A clip is tracks of keys that write fields of the components over time.

- The clip is written in the component (`clip`) or is a config named by `clipName`; the name wins when it is set. Write it in the component: `doc_open` with `create` makes no clip file, so `clipName` can only name one that exists (content_validate says `there is no such config`).
- `playOnStart` (default true) starts the clip when the component is attached; `speed` scales time, 0.001 to 100.
- `clip.loop` true runs it until stopped. Otherwise `clip.repeat` runs it that many times and `clip.yoyo` plays every second run backwards.
- **The clip starts when the component is attached, with the clip it holds then.** A component added empty and given its tracks by scene_set does not start in this session (the log has one error from the attach). Make the node with scene_add_node, then give it all its components in one scene_put whose entry lists them, the clip included (recipe "A clip step by step").
- `clip.subTracks` start another clip, a particle emitter or a sound at a `start` time (describe_type("ClipSubTrack")); `clip.events` are named moments for code.

## Tracks and keys
<!-- keywords: track, keys, ease, path, kind, Float, Color, Rotation -->

A track is an element of `clip.tracks` (scene_list_insert(path="clip.tracks"), or an entry of the scene_put list). It writes one field.

- `path` is `component/<Type>/<field>` on the node of the player and `child/<name>/component/<Type>/<field>` on a child (`child/` can nest). The field is held by value: not an element of a list, a map or an optional.
- `kind` is the type of that field: `Float`, `Bool`, `Color` or `Vec2` (a `Vec2` is animated whole by a `Vec2` track, never as `offset.x`), or `Rotation` for a quaternion field such as `component/TransformComponent/rotation`.
- `keys`: `time` in seconds from the start, `ease` (describe_type("ClipKey") lists the curves, default `Linear`) is the curve of the stretch that starts at this key, so the last key's is unused. A key reads only the value of its track's kind: `value` (a `Vec2`'s x, and `valueY` its y) for `Float`, `on` for `Bool`, `color` for `Color`. A `Rotation` key holds degrees about X, Y and Z in `value`, `valueY`, `valueZ`; each angle moves on its own (350 to 370 is 20 degrees, 0 to 360 a whole circle).
- A `Color` is `{"r": 255, "g": 0, "b": 0, "a": 255}` in a scene_put entry; scene_set takes it whole as "#FF0000" or one channel: `clip.tracks[1].keys[1].color`.
- Two keys at one time are a step. A value outside the field's range is dropped in silence.

## A clip step by step
<!-- keywords: animation example, move a node, track example, clip example, scene_put clip, fade colour -->

A box that slides 200 units right in a second and turns red, then repeats:

1. scene_add_node(name="Box")
2. scene_put(node="Box", snapshot=...) with:

```json
{"components": [
  {"type": "TransformComponent"},
  {"type": "RectComponent", "width": 80, "height": 80},
  {"type": "QuadRendererComponent"},
  {"type": "AnimationPlayerComponent", "clip": {"loop": true, "tracks": [
    {"path": "component/TransformComponent/x", "kind": "Float", "keys": [
      {"time": 0, "value": 0}, {"time": 1, "ease": "QuadOut", "value": 200}]},
    {"path": "component/QuadRendererComponent/color", "kind": "Color", "keys": [
      {"time": 0, "color": {"r": 255, "g": 255, "b": 255, "a": 255}},
      {"time": 1, "color": {"r": 255, "g": 0, "b": 0, "a": 255}}]}]}}]}
```

A field a component entry leaves out gets its default. To change the clip later, write its fields with scene_set (`clip.tracks[0].keys[1].value`); that edits the clip, and the player takes it up when it is attached again (a scene load).

## Check a clip
<!-- keywords: content_validate, track skipped, clip problem, clip does not play, no such config -->

A track that cannot be bound is logged and skipped, and the rest plays. content_validate names it before: `track <i> ('<path>'): <why>` for a path with no such component or field or a field of another type, and `there is no such config` for a `clipName` with no file. The `<i>` counts `clip.tracks` from 0. Fix the path, then validate again.
