# Clips: animation as data

An `AnimationClip` is a file of tracks of keys that write fields of the components below a node, found by reflection paths. `ClipPlayer.h` binds one to a node and plays it as one `Timeline` of `TweenManager::Play` (`Animation/CLAUDE.md`); `Animation/` has no scene, so the data and the binder are here.

| File | Purpose |
|------|---------|
| `AnimationClip.h/.cpp` | `AnimationClip`, `ClipTrack`, `ClipKey`, `ClipTrackKind`, `ClipEventKey`, `ClipSubTrack`, `ClipLimits`, `Sanitize()` / `Sanitized()`, `Duration()` |
| `ClipLibrary.h/.cpp` | `ReadClip(deserializer, name)`, `ReadClipConfig(configs, name)`, `LoadClip(configName)` / `LoadClip(configs, configName)` |
| `../Scene/Components/AnimationPlayerComponent.h/.cpp` | The owner of a clip in a scene, see "The component" |
| `ClipPlayer.h/.cpp` | `PlayClip(tweens, root, clip, options, report)`, `CheckClip(root, clip, configs)`, `ParseClipPath`, `ClipPlayOptions`, `ClipBindReport`, `ClipTrackFault` |
| `ClipEvents.h/.cpp` | `AnimationEvents::ClipEvent`, see "Events" |
| `ClipBinder.h` | Internal: the binding of tracks to a `Timeline` that `PlayClip` and the mixer share, with a sink that says where a sample goes |
| `ClipMixer.h/.cpp` | `ClipMixer`, `ClipLayer`, `ClipChannel`: several clips at weights, see "Mixing" |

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
  <events>
    <event name="Hit" time="0.5" value="3"/>
  </events>
  <subTracks>
    <subTrack kind="Clip" clip="Sparkle" start="0.25" speed="2"/>
  </subTracks>
</Clip>
```

- **Times are seconds from the start of the clip**, numbers are in the units of the field they write (a `Color` is 0..255 per channel). `repeat` runs the whole clip that many times, `yoyo` runs every second run backwards, `loop` runs until cancelled (`repeat` is then unused). `frameClass` is optional: not written, a `loop` is `DecorativeLoop` and any other clip `FiniteEffect`.
- **A key reads only its track's value**: `value` for `Float` (and the x of `Vec2`), `valueY` for its y, `on` for `Bool`, the child `<color r g b a/>` for `Color`; the other fields are ignored, so an editor may keep one key shape.
- **`ease` is the curve of the stretch that starts at that key** (`EaseType`, `Linear` by default); the last key's is unused. Two keys at one time are a step: the later one wins from that time on. The keys of a track are sorted by time (equal times keep their order).
- **`events`** are named moments (`name`, `time`, `value`) and **`subTracks`** other clips by config name (`kind` = `Clip`, `clip`, `start`, `speed`: nested clip seconds per second, 0.001 to 100); both lists are optional and sorted or clamped like keys (events by time; a nameless event or sub-track is dropped).
- **`Duration()`** is the latest key time of any track, event time and sub-track `start`; the length of a nested clip is known only to the player ("Nested clips"). A track holds its last key after its last time and, on playback, its first key before its first time (`ClipPlayer`).
- The array wrappers (`<tracks>`, `<keys>`) take children of any name; the tools write `<item>`.

## Loading

- `LoadClip` is `ReadClipConfig` (the same refusals, nothing logged: what `content_validate` asks) plus one `LOG_ERROR` per message. It refuses with one message per problem, `Clip '<config>': <where>: <what>`, and never stops the program: a missing config, an XML one whose document element is not `Clip`, a cooked one stamped as another type, and every error of the strict read (a malformed number or boolean, an unknown enum name, an unknown key: the read sets the diagnostics to `Error` whatever `ConfigManager::GetDiagnostics()` says). The result is `std::expected<AnimationClip, Vector<String>>`: no default clip stands in for a refused one.
- **Limits** (`ClipLimits`: a clip file is content and reaches the fuzz targets): a file with more tracks, keys of a track, path bytes, events (256) or sub-tracks (32) than the limits, a track with no key, an event or a sub-track with no name, or a sub-track `speed` out of bounds, is refused; `Sanitize()` is what a clip built in code gets, and the loader calls it last: not finite numbers become the default, times and numbers are clamped, `repeat` is at least 1.
- **Cooking:** the cook copies a clip unless the game registers `CookableConfig<AnimationClip>{"<Stem>"}` for its stem (`Cook/CLAUDE.md`, "Registering a config").

## Playing

`PlayClip(TweenManager&, SceneNode& root, const AnimationClip&, ClipPlayOptions, ClipBindReport*)` binds every track once and plays the result as one `Timeline` through `TweenManager::Play`, so the handle is an ordinary one: `Seek` (`Animation/CLAUDE.md`, rule 18), `ScopedTween`, `co_await AwaitTween` and cancel need no code of their own. `repeat`, `yoyo`, `loop` and `frameClass` of the clip are set on the timeline.

- **Paths:** `[child/<name>/]*component/<Type>/<property path>`. `child/<name>` is the first child of that name (compared as text, nothing interned; a name has no `/` and no escape), no `child/` part means `root`, `<Type>` is a registered component type name, the rest is a property path (`PropertyPath.h`: `x`, `inner.depth`) resolved once by `CompileProperty<T>` against the component's type. The field must be **fixed** (held by value: not behind a list, map, optional or pointer) and of the track's kind; a `Vec2` is animated whole by a `Vec2` track, never as `offset.x`, which the reflection does not follow.
- **A track that cannot be bound is one `LOG_ERROR`** `Clip '<name>': track <i> ('<path>'): <why>` and is skipped; the rest plays and `ClipBindReport` counts both. Reasons: a bad path, a missing child or component, an unregistered type, a path that is not found or not fixed, a field of another type, a `readonly` or `hidden` field, a track with no key. A clip with no bound track completes at once. 
- **The timeline:** per track a hold clip from 0 to the first key (so a `Seek` before it still writes the first key), then one clip per stretch from key `i` to `i+1` with the `ease` of key `i`; after the last key nothing writes. `Float`, `Vec2` and `Color` use `Lerp`; a `Bool` is a step (key `i`'s value until the end of the stretch, key `i+1`'s exactly at it, whatever the `ease`). Keys at one time are a zero-length stretch: the later wins.
- **A write** is the compiled offset's `Set` (it refuses `readonly`, `hidden` and a value outside the field's `range`: such a key, or an overshooting ease there, is **dropped in silence**), then `IComponent::OnPropertyWritten(<top-level field>)` so a component that keeps something made from the field (`TransformComponent`'s world matrix) sees it.
- **Lifetime:** a setter holds the bound object, which holds an `IntrusivePtr<IComponent>` per target, so a component removed or a node destroyed while the clip plays is written to harmlessly. The owner of the handle must not itself be a target component: nothing frees either until the tween ends (`AnimationPlayerComponent` calls `Clear()` in `OnDetached`, see "Mixing").
- **`CheckClip(root, clip, configs)`** is the binding without the play: one `ClipTrackFault` per track or sub-track `PlayClip` would skip (a track with no key too), with the text `PlayClip` logs. Both call one resolution (`ResolveTarget`), so they cannot drift; it reads the tree only (a tree taken out of its scene is as good), writes and logs nothing and holds no component after it returns.
- **No allocation after `PlayClip` returns:** `Advance`, `Seek` and every setter allocate nothing, except that a `yoyo` makes the timeline's backward order once, at its first backward leg.

## Events

An event of `events` sends `AnimationEvents::ClipEvent` (`ClipEvents.h`: `name`, `value`, `clip`, `node`; not the `AnimatorComponent`'s `AnimationClipEvent`) with `Emit` from a callback clip of the clip's `Timeline` (`Animation/CLAUDE.md`, rules 12, 16, 18): once when its time is passed, once per iteration of a `repeat`, at `duration - time` on the backward leg of a `yoyo`, and an event past the last key lengthens the clip. `clip` is the config name (`ClipPlayOptions::name`, empty when unnamed, `<embedded>` for the component's own `clip`; a nested clip's event carries the nested name) and `node` the name of the node played on: no pointer, as a pointer could outlive the node. A handler may stop the clip.

- **Never on a `Seek`**: a seek is a look, the events at or before it count as fired.
- **A muted layer is silent**: the sink's `MakeGate()` says whether an event is heard. A plain clip always is; a layer is while it is alive and its weight is above 0, as its fields write only then.

## Nested clips

A `ClipSubTrack` plays the config `clip` as a sub-`Timeline` of its parent's, from `start` seconds at `speed`: every time of the nested clip is divided by `speed` when it is built (`Timeline` has no speed of its own). It is bound through **the same sink and root** as its parent, so its fields are written through the parent's layer (the parent's weight blends them, weight 0 mutes them and their events) and its paths resolve against the parent's root. Its own `repeat`, `yoyo` and `loop` go on its sub-timeline (a `loop` plays one iteration inside a parent, `Animation/CLAUDE.md` rule 13); its `frameClass` is ignored, the parent's decides. Its events carry its own config name.

- **No length:** `Timeline::Insert(at, Timeline)` takes the whole sub-timeline and cannot cut it, so a sub-track has no `length`, and the parent is as long as the latest end of its tracks, events and nested clips (`Duration()` does not know it). A nested clip is a config name only: an embedded one would make `AnimationClip` hold itself.
- **Lookup:** `ReadClipConfig` of `ClipPlayOptions::configs` (the game's `ConfigManager` when null; `CheckClip` takes the same), at bind time, so a changed nested config is seen at the next play.
- **Limits:** a clip a player plays is depth 0 and a nested one is one deeper, at most `kMaxNestingDepth`; at most `kMaxNestedPerPlay` nested clips are asked for in one play. One counter serves the whole play, so a fan-out and a clip that names itself are cut alike. A refused sub-track (unreadable, speed out of bounds, too deep, past the count) is one `LOG_ERROR` `Clip '<parent>': sub-track <i> ('<clip>'): <why>`, counted in `ClipBindReport::subSkipped`, and the rest plays; the report also counts the nested clips' tracks and events.
- **`CheckClip`** asks the same `AdmitNestedClip` with the same counters, so it reports what a play skips: a track fault carries the nested config name in `clip`, a sub-track fault has `track == kNone` and the name it names in `path`, and a cycle shows as the depth refusal.

## Mixing

`ClipMixer::Play(tweens, root, clip, options, weight, report)` plays a clip as a **layer**: the same `Timeline` of `TweenManager::Play` that `PlayClip` makes (binding and log lines are `ClipBinder.h`'s, so a track that does not resolve is the same `LOG_ERROR`), but its setters hand the sample to a **channel** instead of writing. `ClipLayer::GetHandle()` is the ordinary handle (`Seek`, `SetSpeed`, `co_await`); the weight is on the layer, not on `Timeline`, whose values go to a setter.

- **Channel:** one field of one component *object* (paths that reach the same field share it; the same type on two nodes is two channels). It holds the layers' samples and writes their blend as `PlayClip` writes.
- **The blend:** a layer counts on a channel once it has handed a sample (its first frame) and while its weight is above 0; a layer whose clip ended keeps counting with its last sample until it is removed. None counts: nothing is written, the field keeps its value. One counts: its sample exactly. Several: `float` and `Vec2` take the mean weighted by the weights and normalized by their sum (they need not add up to 1), `Color` the same per channel, rounded and clamped to 0..255, `bool` the value of the heaviest, a tie to the layer started later. A clip alone at any weight above 0 is therefore the plain `PlayClip`.
- **Order of writes:** the channel is recomputed after every sample and every change of a weight or removal, so whichever tween runs last in a frame leaves the right field; a field two layers write is written once per layer and `OnPropertyWritten` hears each. A layer that names one field in two tracks has one slot: the later write wins.
- **Weights and transitions:** 0..1, anything else (NaN, infinity) is refused (false, nothing changed). `SetWeight` rewrites the fields at once. `Fade` is a `TweenManager::Start<float>` whose setter is `SetWeight`: the last call is exactly the target, it runs on game time (the clip's `SetSpeed` does not scale it), and a later `Fade`, `SetWeight`, `Remove` or `Clear` cancels it. `CrossFade` fades the incoming layer to 1 and every other to 0 with `removeAtEnd`; start the incoming layer at 0, so its first key is never written ahead of its weight. A mixer holds at most `kMaxLayers` layers: `Play` over it is null with one `LOG_ERROR`.
- **Lifetime:** a setter holds its slot, a channel its component, so a removed component or destroyed node is written to harmlessly. A component that owns the mixer and is the target of a clip is a cycle `owner -> mixer -> channel -> owner`, broken by `Clear()` when it is detached; it never resets the pointer, because the mixer's methods that call back hold a raw scope. `Remove` drops the layer's slots; a layer whose clip finished stays (its last samples count) until removed.
- **Re-entrance:** `OnPropertyWritten` and `onCancel` may call `SetWeight`, `Remove`, `Clear` or `Play` on the same mixer; a removal then only marks the layer (it stops counting at once) and the outermost call compacts the lists.
- **No allocation after `Play` returns:** advancing, `Seek`, `SetWeight` and `Remove` allocate nothing (a `Fade` allocates its tween at its start).

## The component

`AnimationPlayerComponent` (`Scene/Components/`) plays a clip on its own node and the nodes below it. The clip is **either** a config named by `clipName` (the stem of `config/<name>.xml`, read like `LoadClip`) **or** written in the node file as the field `clip`; the name wins when it is not empty, so an instance of a node file that writes `clipName=""` puts its own `<clip>` over a reference. Fields: `playOnStart` (default true), `speed` (clip seconds per second, 0.001 to 100). A node file writes `<component type="AnimationPlayerComponent" clipName="Pulse" speed="2"/>` or `<component type="AnimationPlayerComponent"><clip repeat="2"><tracks>...</tracks></clip></component>`.

- **Playing:** the component holds one `ClipMixer` for its whole life (made at the first layer) and every clip is a layer of it, in the tweens of `CoreManager`. Its own clip is the layer with the **empty name**: `Play()` starts it at weight 1 with the handle's `SetSpeed(speed)`, replacing the one that plays, and leaves the other layers alone. It subscribes to no update: a playing one costs its tweens and nothing else. `Stop()` removes **every** layer (the fields keep their last value), `IsPlaying()` is true while any layer's clip runs. `Seek(seconds)` and `GetTime()` are the handle's of the **primary layer**, the one started last by `Play` or `CrossFade` (`PlayLayer` makes none): false and 0 without one. `Play()` is false with one `LOG_ERROR` when the clip cannot be had.
- **The cache:** the clip is read, or the embedded one `Sanitized()` (a node file reaches the reflection reader, which does not limit it), at the first `Play` and kept. A write of `clipName` or `clip` drops it, so it takes effect at the next `Play` and changes nothing for the clip that plays; a write of `speed` applies to the live handle; a changed config file is not seen. Track indexes in `PlayClip`'s log lines are those of the sanitized clip, `ReportProblems` counts the authored ones.
- **What ends it:** `OnDetached` (the node removed, `RemoveComponent`, the scene destroyed) and `OnEnabledChanged(false)` call `Clear()` on the mixer; enabling starts nothing (`playOnStart` is for the attach). The `Clear()` in `OnDetached` frees a clip whose track names the player's own node.
- **Layers:** a name is a config stem and the empty one is the component's own clip. `PlayLayer(name, weight)` starts it at `weight`, replacing the layer of that name and leaving the weights of the others; `SetLayerWeight`, `FadeLayer(name, weight, seconds)` (linear) and `StopLayer` (removes at once: the field takes the blend of the others) are false for a name that has no layer, `GetLayerWeight` is 0 for it; `CrossFade(name, seconds)` starts the clip at weight 0, fades it in and every other layer out (removed at the end), linear, and makes it the primary layer. A start that fails (unreadable config, weight outside 0..1, `kMaxLayers` reached, no clip of its own) is false with one `LOG_ERROR` naming the node. A named clip is read at each call, not cached. `SetSpeed` and a write of `speed` reach every layer that plays, and layers started later get it. A layer is started by code or a binding, not authored in a node file: `ReportProblems` checks the own clip only.
- **While editing** no frame advances the tweens (`Edit/CLAUDE.md`, "Play session").
- **The methods** `Play`, `Stop`, `Seek`, `SetSpeed`, `GetTime`, `IsPlaying` and the six layer methods are `BE_FUNCTION`. `call_method` reaches only the roots a service registers (`game`), none leads to a node's component; `scene_set` of the fields works as it is.
- **`content_validate`** (`ReportProblems`): the config is read without a log (`ReadClipConfig`) or the embedded clip taken as written, then `CheckClip` against the node, nested clips followed: each fault is an `Error` of the field `clipName` or `clip`, `track <i> ('<path>') of clip '<nested>': <why>` (no `of clip` for the clip itself) or `sub-track <i> ('<clip>'): <why>`; a config that cannot be read is an `Error` per message; more tracks, events or sub-tracks than `ClipLimits` is one `Error` each (the rest are cut); neither a name nor anything to play is a `Warning`.
- **In content:** an instance overrides a field whole, as any component's: `<node ref="nodes/Pulser"><components><component type="AnimationPlayerComponent" speed="2"/></components></node>`, `clipName="Other"`, or `clipName=""` with a `<clip>` to put its own clip over the file's reference. A save of an instance whose clip differs from its file writes one `<patch-set at-path="clip">` with the changed fields of the clip, `tracks` and `subTracks` always whole (an item has no name to select it by) and `events` by name unless two share one, and loads back equal. The findings of `content_validate` stand at the instance (`Component <node>|AnimationPlayerComponent|clip`), also where a patch removed the child a track names.
- **Not yet:** pausing (speed is above 0); particle and sound sub-tracks (stage 5). A scene that is not the active one keeps its clips running (the tweens look at no scene).
