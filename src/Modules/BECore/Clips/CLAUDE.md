# Clips: animation as data

An `AnimationClip` is a file of tracks of keys that write fields of the components below a node, found by reflection paths. `ClipPlayer.h` binds one to a node and plays it as one `Timeline` of `TweenManager::Play` (`Animation/CLAUDE.md`); this folder, not `Animation/`, holds the data and the binder because `Animation/` has no scene in it.

| File | Purpose |
|------|---------|
| `AnimationClip.h/.cpp` | `AnimationClip`, `ClipTrack`, `ClipKey`, `ClipTrackKind`, `ClipLimits`, `Sanitize()` / `Sanitized()`, `Duration()` |
| `ClipLibrary.h/.cpp` | `ReadClip(deserializer, name)`, `ReadClipConfig(configs, name)`, `LoadClip(configName)` / `LoadClip(configs, configName)` |
| `../Scene/Components/AnimationPlayerComponent.h/.cpp` | The owner of a clip in a scene, see "The component" |
| `ClipPlayer.h/.cpp` | `PlayClip(tweens, root, clip, options, report)`, `CheckClip(root, clip)`, `ParseClipPath`, `ClipPlayOptions`, `ClipBindReport`, `ClipTrackFault` |

## The file

A clip is a config (`config/<Name>.xml`, the key of `LoadClip` is the file stem; prefix it with the game name, as a node file's). The document element is `Clip`:

```xml
<Clip repeat="2" yoyo="true" frameClass="Interactive">
  <tracks>
    <track path="component/TransformComponent/x" kind="Float">
      <keys>
        <key time="0" value="0"/>
        <key time="0.5" ease="QuadOut" value="120"/>
        <key time="1" value="40"/>
      </keys>
    </track>
    <track path="child/Label/component/SpriteRendererComponent/flipX" kind="Bool">
      <keys>
        <key time="0" on="false"/>
        <key time="0.5" on="true"/>
      </keys>
    </track>
    <track path="component/QuadRendererComponent/color" kind="Color">
      <keys>
        <key time="0"><color r="255" g="0" b="0" a="255"/></key>
        <key time="1" ease="SineInOut"><color r="0" g="0" b="255" a="128"/></key>
      </keys>
    </track>
    <track path="component/TransformComponent/scaleX" kind="Float">
      <keys>
        <key time="0" value="1"/>
        <key time="0.25" value="2"/>
      </keys>
    </track>
  </tracks>
</Clip>
```

- **Times are seconds from the start of the clip**, numbers are in the units of the field they write (a `Color` is 0..255 per channel). `repeat` runs the whole clip that many times, `yoyo` runs every second run backwards, `loop` runs until cancelled (`repeat` is then unused). `frameClass` is optional: not written, a `loop` is `DecorativeLoop` and any other clip `FiniteEffect`.
- **A key holds a value for each kind and reads only its track's**: `value` for `Float` (and the x of `Vec2`), `valueY` for the y of `Vec2`, `on` for `Bool`, the child `<color r g b a/>` for `Color`. The other fields of a key are ignored, so an editor may keep one key shape.
- **`ease` is the curve of the stretch that starts at that key** (`EaseType`, `Linear` by default); the last key's is unused. Two keys at one time are a step: the later one wins from that time on. The keys of a track are sorted by time (equal times keep their order).
- **`Duration()`** is the latest key time of any track. A track holds its last key after its last time and, on playback, its first key before its first time (`ClipPlayer`).
- The array wrappers (`<tracks>`, `<keys>`) take children of any name; the tools write `<item>`.

## Loading

- `LoadClip` is `ReadClipConfig` (the same refusals, nothing logged: what `content_validate` asks) plus one `LOG_ERROR` per message. It refuses with one message per problem, `Clip '<config>': <where>: <what>`, and never stops the program: a missing config, an XML one whose document element is not `Clip`, a cooked one stamped as another type (a read by name would take it for an empty clip), and every error of the strict read (a malformed number or boolean, an unknown enum name such as a track `kind`, an unknown key: the read sets the diagnostics to `Error` itself, whatever `ConfigManager::GetDiagnostics()` says). The result is `std::expected<AnimationClip, Vector<String>>`: no default clip stands in for a refused one.
- **Limits** (`ClipLimits`: a clip file is content and reaches the fuzz targets): a file with more tracks, keys of a track or path bytes than the limits, or a track with no key, is refused; `Sanitize()` is what a clip built in code gets, and the loader calls it last: not finite numbers become the default, times and numbers are clamped, `repeat` is at least 1.
- **Cooking:** the cook copies a clip unless the game registers `CookableConfig<AnimationClip>{"<Stem>"}` for its stem (`Cook/CLAUDE.md`, "Registering a config"); a cooked clip is checked by its content stamp. The engine registers none: it has no clip content yet.

## Playing

`PlayClip(TweenManager&, SceneNode& root, const AnimationClip&, ClipPlayOptions, ClipBindReport*)` binds every track once and plays the result as one `Timeline` through `TweenManager::Play`, so the handle is an ordinary one: `Seek` (`Animation/CLAUDE.md`, rule 18), `ScopedTween`, `co_await AwaitTween` and cancel need no code of their own. `repeat`, `yoyo`, `loop` and `frameClass` of the clip are set on the timeline.

- **Paths:** `[child/<name>/]*component/<Type>/<property path>`. `child/<name>` is the first child of that name (compared as text, nothing interned; a name has no `/` and no escape), no `child/` part means `root`, `<Type>` is a registered component type name, the rest is a property path (`PropertyPath.h`: `x`, `inner.depth`) resolved once by `CompileProperty<T>` against the component's type. The field must be **fixed** (held by value: not behind a list, map, optional or pointer) and of the track's kind; a `Vec2` is animated whole by a `Vec2` track, never as `offset.x`, which the reflection does not follow.
- **A track that cannot be bound is one `LOG_ERROR`** `Clip '<name>': track <i> ('<path>'): <why>` and is skipped; the rest plays and `ClipBindReport` counts both. Reasons: a bad path, a missing child or component, an unregistered type, a path that is not found or not fixed, a field of another type, a `readonly` or `hidden` field, a track with no key. A clip with no bound track is a timeline of no length and completes at once. A clip played with no `name` is called `(unnamed)`.
- **The timeline:** per track a hold clip from 0 to the first key (so a `Seek` before it still writes the first key), then one clip per stretch from key `i` to `i+1` with the `ease` of key `i`; after the last key nothing writes and the field keeps its last value. `Float`, `Vec2` and `Color` use `Lerp`; a `Bool` is a step (the stretch writes key `i`'s value until its end and key `i+1`'s exactly at it, whatever the `ease`). Keys at one time are a zero-length stretch: the later wins.
- **A write** is the compiled offset's `Set` (it refuses `readonly`, `hidden` and a value outside the field's `range`, so a key beyond a `range`, or an overshooting ease such as `BackOut` or `ElasticOut` there, is **dropped in silence** and the field keeps its last accepted value), then `IComponent::OnPropertyWritten(<top-level field>)` so a component that keeps something made from the field (`TransformComponent`'s world matrix) sees it. The write is by reflection and bypasses the component's setters.
- **Lifetime:** a setter holds one `IntrusivePtr` to the bound object, which holds an `IntrusivePtr<IComponent>` per target, so a component removed from its node, or a node destroyed, while the clip plays is written to harmlessly (nothing it does reaches the scene again). The owner of the handle must not itself be a target component: it holds the handle, the handle's setters hold the component, and nothing frees either until the tween ends (`AnimationPlayerComponent` holds one and cancels it in `OnDetached`; a clip that names its own player is still freed).
- **`CheckClip(root, clip)`** is the binding without the play: one `ClipTrackFault{track, path, reason}` per track `PlayClip` would skip (a track with no key too), with the text `PlayClip` logs. Both call one resolution (`ResolveTarget`), so they cannot drift; it reads the tree only (a `const SceneNode`, a tree taken out of its scene is as good), writes and logs nothing and holds no component after it returns.
- **No allocation after `PlayClip` returns:** `Advance`, `Seek` and every setter allocate nothing, except that a clip with `yoyo` (or `loop` with it) makes the timeline's backward order once, at its first backward leg (`Timeline::BuildBackwardOrder`).
- **Not yet:** mixing, events, sub-tracks.

## The component

`AnimationPlayerComponent` (`Scene/Components/`) plays a clip on its own node and the nodes below it. The clip is **either** a config named by `clipName` (the stem of `config/<name>.xml`, read like `LoadClip`) **or** written in the node file as the field `clip`; the name wins when it is not empty, so an instance of a node file that writes `clipName=""` puts its own `<clip>` over a reference. Fields: `playOnStart` (default true), `speed` (clip seconds per second, 0.001 to 100). No format of its own, so no migration; a node file writes `<component type="AnimationPlayerComponent" clipName="Pulse" speed="2"/>` or `<component type="AnimationPlayerComponent"><clip repeat="2"><tracks>...</tracks></clip></component>`.

- **Playing:** `Play()` is `PlayClip` into the tweens of `CoreManager`, held by a `ScopedTween`, then `SetSpeed(speed)` of the handle; a second `Play` cancels the first. The component subscribes to no update: a playing one costs its tween and nothing else. `Stop()` cancels (the fields keep their last value), `Seek(seconds)` is the handle's and is false when nothing plays, `GetTime()` is the handle's (the duration after the clip finished, 0 after a `Stop`), `IsPlaying()` is not finished. `Play()` is false with one `LOG_ERROR` naming the node and the config when the clip cannot be had (a refused or missing config, or neither name nor tracks); a load goes on.
- **The cache:** the clip is read, or the embedded one `Sanitized()` (a node file reaches the reflection reader, which does not limit it), at the first `Play` and kept. `OnPropertyWritten` of `clipName` or `clip` (`scene_set`, the inspector: `WantsInspectorWrites`) drops it, so a write takes effect at the next `Play` and changes nothing for the clip that plays; a write of `speed` applies to the live handle; a change of the config file on disk is not seen. Track indexes in `PlayClip`'s log lines are those of the sanitized clip (a track with no key is dropped), `ReportProblems` counts the authored ones.
- **What ends it:** `OnDetached` (the node removed, `RemoveComponent`, the scene destroyed) and `OnEnabledChanged(false)` cancel the handle; enabling does not start one (`playOnStart` is for the attach). The cancel in `OnDetached` is what frees a clip whose track names the player's own node: its setters hold the player, which holds the handle.
- **While editing** no frame advances the tweens (`Edit/CLAUDE.md`, "Play session"), so a clip started at attach waits and writes at the first frame of a Play; a Stop clears the tweens and restores the scenes, whose new players start again and wait.
- **The methods** `Play`, `Stop`, `Seek`, `SetSpeed`, `GetTime`, `IsPlaying` are `BE_FUNCTION`: listed by `describe_type` and run by `CallMethod`. `call_method` reaches only the roots a service registers (`game`), and none leads to a node's component, so a client starts a clip through a root its game registers; `scene_set` of the fields works as it is.
- **`content_validate`** (`ReportProblems`): the config is read without a log (`ReadClipConfig`) or the embedded clip taken as written, then `CheckClip` against the node; each track that does not resolve is an `Error` of the field `clipName` or `clip`, `track <i> ('<path>'): <why>`; a config that cannot be read is an `Error` per message; a clip of more tracks than `ClipLimits::kMaxTracks` is one `Error` (the rest are cut); neither a name nor a track is a `Warning`.
- **In content:** an instance overrides a field whole, as any component's: `<node ref="nodes/Pulser"><components><component type="AnimationPlayerComponent" speed="2"/></components></node>`, `clipName="Other"`, or `clipName=""` with a `<clip>` to put its own clip over the file's reference; `<patch-set at-path="components[type=AnimationPlayerComponent]" speed="4"/>` works too. A save of an instance whose clip differs from its file writes one `<patch-set at-path="clip">` with the changed fields of the clip, `tracks` always whole (a track and a key have no name to select them by), and loads back equal. The findings of `content_validate` stand at the instance (`Component <node>|AnimationPlayerComponent|clip`), also where a patch removed the child a track names.
- **Not yet:** pausing (speed is above 0), mixing, events. A scene that is not the active one keeps its clips running (the tweens look at no scene).
