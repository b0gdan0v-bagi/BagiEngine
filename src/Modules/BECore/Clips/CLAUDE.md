# Clips: animation as data

An `AnimationClip` is a file of tracks of keys that write fields of the components below a node, found by reflection paths. `ClipPlayer.h` binds one to a node and plays it as one `Timeline` of `TweenManager::Play` (`Animation/CLAUDE.md`).

| File | Purpose |
|------|---------|
| `AnimationClip.h/.cpp` | `AnimationClip` and its parts (`ClipTrack`, `ClipKey`, `ClipEventKey`, `ClipSubTrack`), `ClipLimits`, `Sanitize()`, `Duration()` |
| `ClipLibrary.h/.cpp` | `ReadClip(deserializer, name)`, `ReadCookedClip`, `ReadClipConfig(configs, name)`, `LoadClip(configName)` / `LoadClip(configs, configName)` |
| `../Scene/Components/AnimationPlayerComponent.h/.cpp` | The owner of a clip in a scene, see "The component" |
| `ClipPlayer.h/.cpp` | `PlayClip(tweens, root, clip, options, report)`, `CheckClip(root, clip, configs)`, `ParseClipPath`, `ClipPlayOptions`, `ClipBindReport`, `ClipTrackFault` |
| `ClipEvents.h/.cpp` | `AnimationEvents::ClipEvent`, see "Events" |
| `ClipBinder.h` | Internal: the binding to a `Timeline` that `PlayClip` and the mixer share, with a sink that says where a sample goes |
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
    <subTrack kind="Particle" target="child/Sparks" start="0.5" length="1"/>
    <subTrack kind="Sound" target="sounds/Blip.wav" start="0.25" volume="0.8"/>
  </subTracks>
</Clip>
```

- **Times are seconds from the start of the clip**, numbers are in the units of the field they write (a `Color` is 0..255 per channel). `repeat` runs the whole clip that many times, `yoyo` every second run backwards, `loop` until cancelled. `frameClass` unset: a `loop` is `DecorativeLoop`, any other clip `FiniteEffect`.
- **A key reads only its track's value**: `value` for `Float` (and the x of `Vec2`), `valueY` for its y, `on` for `Bool`, the child `<color r g b a/>` for `Color`; the rest is ignored.
- **`ease` is the curve of the stretch that starts at that key** (`EaseType`, `Linear` by default); the last key's is unused. Two keys at one time are a step: the later one wins from that time on. The keys of a track are sorted by time (equal times keep their order).
- **`events`** are named moments (`name`, `time`, `value`) and **`subTracks`** what plays from a `start`: `Clip` (another clip by config name `clip`, at `speed` 0.001 to 100, nested clip seconds per second; only this kind reads them), `Particle` (the emitter on node `target`, empty is the root, for `length` seconds) or `Sound` (the file `target`, at `volume` 0..1); both lists are optional and sorted or clamped like keys (a sub-track `Sanitize` cannot make playable is dropped).
- **`Duration()`** is the latest key time of any track, event time, sub-track `start` and end of a `Particle` stretch; the length of a nested clip is known only to the player ("Nested clips").
- The array wrappers (`<tracks>`, `<keys>`) take children of any name.

## Loading

- `LoadClip` is `ReadClipConfig` (the same refusals, nothing logged: what `content_validate` asks) plus one `LOG_ERROR` per message. It refuses with one message per problem, `Clip '<config>': <where>: <what>`, and never stops the program: a missing config, a document element that is not `Clip`, a cooked one stamped as another type, and every error of the strict read (a malformed number or boolean, an unknown enum name or key, whatever `ConfigManager::GetDiagnostics()` says). No default clip stands in for a refused one.
- **Limits** (`ClipLimits`: a clip file is content and reaches the fuzz targets): a file with more tracks, keys of a track, path bytes, events (256) or sub-tracks (32) than the limits, a track with no key, an event or a `Clip` sub-track with no name, a `Clip` `speed` out of bounds, a `Particle` with a `length` not above 0, a `Sound` with no `target` or a `target` over 256 bytes, is refused; `Sanitize()` (what a code-built clip gets, and the loader's last step) turns a not finite number into the default (a `speed` out of bounds of any kind is 1), clamps the rest and makes `repeat` at least 1. A message is one line of at most `kMaxProblemBytes`: a control character of the file becomes `?`.
- **Cooking:** a clip is copied unless the game registers `CookableConfig<AnimationClip>{"<Stem>"}` (`Cook/CLAUDE.md`).

## Playing

`PlayClip(TweenManager&, SceneNode& root, const AnimationClip&, ClipPlayOptions, ClipBindReport*)` binds every track once and plays the result as one `Timeline` through `TweenManager::Play`, so the handle is an ordinary one: `Seek` (`Animation/CLAUDE.md`, rule 18), `ScopedTween`, `co_await` and cancel need no code of their own. `repeat`, `yoyo`, `loop` and `frameClass` of the clip are set on the timeline.

- **Paths:** `[child/<name>/]*component/<Type>/<property path>`. `child/<name>` is the first child of that name (compared as text, no `/` in a name), no `child/` part means `root`, `<Type>` is a registered component type name, the rest a property path (`PropertyPath.h`: `x`, `inner.depth`) resolved once by `CompileProperty<T>`. The field must be **fixed** (held by value: not behind a list, map, optional or pointer) and of the track's kind; a `Vec2` is animated whole by a `Vec2` track, never as `offset.x`.
- **A track that cannot be bound is one `LOG_ERROR`** `Clip '<name>': track <i> ('<path>'): <why>` and is skipped; the rest plays and `ClipBindReport` counts both. Reasons: a bad path, a missing child or component, an unregistered type, a path that is not found or not fixed, a field of another type, a `readonly` or `hidden` field, no key. A clip with no bound track completes at once.
- **The timeline:** per track a hold clip from 0 to the first key (so a `Seek` before it still writes the first key), then one clip per stretch from key `i` to `i+1` with the `ease` of key `i`; nothing writes after the last key. `Float`, `Vec2` and `Color` use `Lerp`; a `Bool` is a step (key `i`'s value until the end of the stretch, key `i+1`'s exactly at it, whatever the `ease`).
- **A write** is the compiled offset's `Set` (it refuses `readonly`, `hidden` and a value outside the field's `range`: such a key, or an overshooting ease, is **dropped in silence**), then `IComponent::OnPropertyWritten(<top-level field>)`.
- **Lifetime:** a setter holds the bound object, which holds an `IntrusivePtr<IComponent>` per target, so a component removed or a node destroyed while the clip plays is written to harmlessly. The owner of the handle must not itself be a target component: nothing frees either until the tween ends (`AnimationPlayerComponent` calls `Clear()` in `OnDetached`).
- **`CheckClip(root, clip, configs)`** is the binding without the play: one `ClipTrackFault` per track or sub-track `PlayClip` would skip, with the text `PlayClip` logs. Both call one resolution per kind (`ResolveTarget`, `ResolveParticleTarget`, `AdmitNestedClip`), so they cannot drift; it reads the tree only, writes and logs nothing and holds no component after it returns.
- **No allocation after `PlayClip` returns** (nor after `ClipMixer::Play`, `SetWeight`, `Remove`): `Advance`, `Seek` and every setter allocate nothing, but a `yoyo` makes the timeline's backward order once, at its first backward leg.

## Events

An event of `events` sends `AnimationEvents::ClipEvent` (`ClipEvents.h`: `name`, `value`, `clip`, `node`; not the `AnimatorComponent`'s `AnimationClipEvent`) with `Emit` from a callback clip of the clip's `Timeline` (`Animation/CLAUDE.md`, rules 12, 16, 18): once when its time is passed, once per iteration of a `repeat`, at `duration - time` on a `yoyo`'s backward leg; an event past the last key lengthens the clip. `clip` is the config name (`ClipPlayOptions::name`, empty when unnamed, `<embedded>` for the component's own `clip`, a nested clip's own name) and `node` the name of the node played on, no pointer. A handler may stop the clip.

- **Never on a `Seek`**: a seek is a look, the events at or before it count as fired.
- **A muted layer is silent**: the sink's `MakeGate()` says whether an event (or a particle stretch) is heard: a plain clip always is, a layer while it is alive and its weight is above 0.

## Nested clips

A `Clip` sub-track plays the config `clip` as a sub-`Timeline` of its parent's, from `start` at `speed`: every time of the nested clip is divided by `speed` when it is built (`Timeline` has no speed of its own). It is bound through **the same sink and root** as its parent, so its fields are written through the parent's layer (the parent's weight blends them, weight 0 mutes them and their events) and its paths resolve against the parent's root. Its `repeat`, `yoyo` and `loop` go on its sub-timeline (a `loop` plays one iteration, `Animation/CLAUDE.md` rule 13); its `frameClass` is ignored; its events carry its own name.

- **No length:** `Timeline::Insert(at, Timeline)` cannot cut the sub-timeline, so a `Clip` sub-track has no `length`, so the parent is as long as the latest end of its parts (`Duration()` does not know a nested one). A nested clip is a config name only: an embedded one would make `AnimationClip` hold itself.
- **Lookup:** `ReadClipConfig` of `ClipPlayOptions::configs` (the game's `ConfigManager` when null) at bind time, so a changed nested config is seen at the next play.
- **Limits:** a clip a player plays is depth 0, a nested one is one deeper, at most `kMaxNestingDepth`; at most `kMaxNestedPerPlay` nested clips are asked for in one play, one counter, so a fan-out and a clip that names itself are cut alike. A refused sub-track (unreadable, speed out of bounds, too deep, past the count) is one `LOG_ERROR` `Clip '<parent>': sub-track <i> ('<clip>'): <why>`, counted in `ClipBindReport::subSkipped`; the rest plays.
- **`CheckClip`** asks the same `AdmitNestedClip` with the same counters, so it reports what a play skips: a track fault carries the nested config name in `clip`, a sub-track fault has `track == kNone` and the name it names in `path`, and a cycle shows as the depth refusal.

## Particle sub-tracks

A `Particle` sub-track plays the `ParticleEmitterComponent` of the node `target` (`child/<name>[/child/<name>]*` below the root, empty is the root) while the clip's time is inside `(start, start + length)`, both times `timeScale` (a nested clip's speed divides them). It is one tween clip over 0 to 1 whose setter edge-triggers `Play()` and `Stop()`: a tween, not two callbacks, because a `yoyo`'s backward leg runs the clip mirrored and a callback `Stop` would come before its `Play`. A hold before it (as a track has) makes a seek back before the stretch stop the emitter.

- A `repeat` plays it once per iteration, a `yoyo`'s backward leg again; a muted layer is silent ("Events"), weight 0 stops it and a weight above 0 starts it again.
- **A `Seek` into the stretch starts the emitter**, one to or past its end stops it: a tween's setter is called with the value, and an effect has no state to look at ("never on a seek" is the callbacks').
- **Stopped when the timeline dies**, however the clip ends (cancel, `Stop()` of the component, `Clear()`, a removed layer or node): the setter's counted state stops an emitter it started in its destructor. Never `Clear()`: the live particles finish.
- `ParticleEmitterComponent::playOnStart` defaults to true: an emitter a clip drives is authored `playOnStart="false"`.
- A target that does not resolve is one `LOG_ERROR` `Clip '<parent>': sub-track <i> ('<target>'): <why>`, skipped and counted in `ClipBindReport::subSkipped` (`particles` counts the bound); `CheckClip` reports it as a sub-track fault with the target in `path`.

## Sound sub-tracks

A `Sound` sub-track asks `CoreManager::GetAudio().Play` for the file `target` on the `Sfx` bus at `volume`, from a callback at `start`, with the events' rules: once per iteration, mirrored on a `yoyo`'s backward leg, **never on a `Seek`**, silent from a muted layer. The clip is loaded at bind time (as `AudioSourceComponent` does), so a frame never decodes; a play allocates nothing. It has no length and the clip never stops it. A file that is not there (`FileSystem::Exists`) or does not decode is one `LOG_ERROR` as a particle's is, skipped and counted in `subSkipped` (`sounds` counts the bound). `CheckClip` asks the same `SoundTargetProblem` (existence only, no decode) and reports it as a sub-track fault.

## Mixing

`ClipMixer::Play(tweens, root, clip, options, weight, report)` plays a clip as a **layer**: the same `Timeline` that `PlayClip` makes (binding and log lines are `ClipBinder.h`'s), but its setters hand the sample to a **channel** instead of writing. `ClipLayer::GetHandle()` is the ordinary handle; the weight is on the layer, not on `Timeline`.

- **Channel:** one field of one component *object* (paths that reach the same field share it; the same type on two nodes is two channels). It holds the layers' samples and writes their blend as `PlayClip` writes.
- **The blend:** a layer counts on a channel once it has handed a sample and while its weight is above 0; one whose clip ended keeps counting with its last sample until removed. None counts: the field keeps its value. One: its sample exactly. Several: `float` and `Vec2` the mean weighted by the weights and normalized by their sum, `Color` the same per channel (rounded, clamped to 0..255), `bool` the value of the heaviest, a tie to the layer started later. A clip alone at any weight above 0 is therefore the plain `PlayClip`.
- **Order of writes:** the channel is recomputed after every sample and change of a weight or removal, so whichever tween runs last leaves the right field. A layer that names one field in two tracks has one slot: the later write wins.
- **Weights and transitions:** 0..1, anything else (NaN, infinity) is refused (false, nothing changed). `SetWeight` rewrites at once. `Fade` is a `TweenManager::Start<float>` whose setter is `SetWeight` (its last call exactly the target; game time, not scaled by the clip's `SetSpeed`); a later `Fade`, `SetWeight`, `Remove` or `Clear` cancels it. `CrossFade` fades the incoming layer to 1 and every other to 0 with `removeAtEnd`; start the incoming layer at 0, so its first key is never written ahead of its weight. At most `kMaxLayers` layers: `Play` over it is null with one `LOG_ERROR`.
- **Lifetime:** a setter holds its slot, a channel its component, so a removed component or destroyed node is written to harmlessly. A component that owns the mixer and is the target of a clip is a cycle `owner -> mixer -> channel -> owner`, broken by `Clear()` in `OnDetached`, which never resets the pointer (the mixer's methods that call back hold a raw scope). A layer whose clip finished stays (its last samples count) until `Remove`.
- **Re-entrance:** `OnPropertyWritten` and `onCancel` may call `SetWeight`, `Remove`, `Clear` or `Play` on the same mixer; a removal only marks the layer and the outermost call compacts the lists.

## The component

`AnimationPlayerComponent` (`Scene/Components/`) plays a clip on its own node and the nodes below it. The clip is **either** a config named by `clipName` (the stem of `config/<name>.xml`, read like `LoadClip`) **or** written in the node file as the field `clip`; the name wins when it is not empty. Fields: `playOnStart` (default true), `speed` (clip seconds per second, 0.001 to 100). A node file writes `<component type="AnimationPlayerComponent" clipName="Pulse"/>` or a `<clip>` child.

- **Playing:** the component holds one `ClipMixer` for its whole life, every clip a layer of it in the tweens of `CoreManager`, and subscribes to no update. Its own clip is the layer with the **empty name**: `Play()` starts it at weight 1 with the handle's `SetSpeed(speed)`, replacing the one that plays, and is false with one `LOG_ERROR` when the clip cannot be had. `Stop()` removes **every** layer (the fields keep their last value), `IsPlaying()` is true while any layer's clip runs. `Seek(seconds)` and `GetTime()` are the handle's of the **primary layer**, the one started last by `Play` or `CrossFade`: false and 0 without one.
- **The cache:** the clip is read, or the embedded one `Sanitized()` (a node file's reflection reader does not limit it), at the first `Play` and kept. A write of `clipName` or `clip` drops it (it takes effect at the next `Play`), a write of `speed` applies to the live handle, a changed config file is not seen. Track indexes in `PlayClip`'s log lines are those of the sanitized clip.
- **What ends it:** `OnDetached` (the node removed, `RemoveComponent`, the scene destroyed) and `OnEnabledChanged(false)` call `Clear()` on the mixer; enabling starts nothing (`playOnStart` is for the attach). The `Clear()` in `OnDetached` frees a clip whose track names the player's own node.
- **Layers:** a name is a config stem. `PlayLayer(name, weight)` replaces the layer of that name; `SetLayerWeight`, `FadeLayer(name, weight, seconds)` (linear) and `StopLayer` (removes at once) are false for a name with no layer, `GetLayerWeight` is 0; `CrossFade(name, seconds)` starts the clip at weight 0, fades it in and every other layer out (removed at the end) and makes it the primary layer. A start that fails (unreadable config, weight outside 0..1, `kMaxLayers`) is false with one `LOG_ERROR`. A named clip is read at each call; `SetSpeed` and a write of `speed` reach every layer, also later ones. Layers are started by code, never authored in a node file.
- **The methods** (`Play`, `Stop`, `Seek`, `SetSpeed`, `GetTime`, `IsPlaying`, the six layer ones) are `BE_FUNCTION`; `call_method` reaches no node's component (only the roots a service registers).
- **`content_validate`** (`ReportProblems`): the config is read without a log (`ReadClipConfig`) or the embedded clip taken as written, then `CheckClip` against the node, nested clips followed: each fault is an `Error` of the field `clipName` or `clip`, `track <i> ('<path>') of clip '<nested>': <why>` or `sub-track <i> ('<clip or target>'): <why>`; a config that cannot be read is an `Error` per message; more tracks, events or sub-tracks than `ClipLimits` is one `Error` each; neither a name nor anything to play is a `Warning`.
- **In content:** an instance overrides a field whole, as any component's (`speed="2"`, `clipName="Other"`, or `clipName=""` with a `<clip>` over the file's reference). A save of an instance whose clip differs writes one `<patch-set at-path="clip">` with the changed fields, `tracks` and `subTracks` always whole (an item has no name to select it by) and `events` by name unless two share one, and loads back equal. `content_validate` findings stand at the instance.
- **Not yet:** pausing (speed is above 0). A scene that is not the active one keeps its clips running (the tweens look at no scene).
