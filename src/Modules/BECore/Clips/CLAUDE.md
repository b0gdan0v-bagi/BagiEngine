# Clips: animation as data

An `AnimationClip` is a file of tracks of keys that write fields of the components below a node, found by reflection paths. `ClipPlayer.h` binds one to a node and plays it as one `Timeline` of `TweenManager::Play` (`Animation/CLAUDE.md`). The page for people is `docs/guide/animation-clips.md`.

## The file

A clip is a config (`config/<Name>.xml`, the key of `LoadClip` is the file stem; prefix it with the app name). The document element is `Clip`:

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
    <subTrack kind="Sound" target="assets/sounds/Blip.wav" start="0.25" volume="0.8"/>
  </subTracks>
</Clip>
```

- **Times are seconds from the start of the clip**, numbers are in the units of the field they write (a `Color` is 0..255 per channel). `repeat`, `yoyo` and `loop` are the timeline's (`Animation/CLAUDE.md`, rules 13, 16). `frameClass` unset: a `loop` is `DecorativeLoop`, any other clip `FiniteEffect`.
- **A key reads only its track's value**: `value` for `Float` (and the x of `Vec2`), `valueY` for its y, `on` for `Bool`, the child `<color>` for `Color`, `value`, `valueY` and `valueZ` for `Rotation` (degrees about X, Y, Z); the rest is ignored.
- **`ease` is the curve of the stretch that starts at that key** (`Linear` by default). Two keys at one time are a step: the later one wins from that time on.
- **`events`** are named moments; **`subTracks`** play from a `start`: `Clip` (config name `clip` at `speed` above 0, bounded by `AnimationPlayerComponent::kMinSpeed` / `kMaxSpeed`; only this kind reads them), `Particle` (the emitter on node `target`, empty is the root, for `length` seconds) or `Sound` (the file `target` at `volume` 0..1). The array wrappers take children of any name.

## Loading

- `LoadClip` refuses with one `LOG_ERROR` per problem, `Clip '<config>': <where>: <what>`, and never stops the program: a missing config, a wrong document element or cooked type, any error of the strict read, content past `ClipLimits`, or an entry that cannot play (no key, no name, a `Sound` with no `target`, a `Clip` `speed` out of bounds, a `Particle` `length` not above 0). No default clip stands in for a refused one. `ReadClipConfig` gives the same refusals without logging (`content_validate`).
- **`Sanitize()`** (what a code-built clip gets, and the loader's last step) makes any values safe to play (`AnimationClip.h`).
- **Cooking:** a clip is copied unless the app registers `CookableConfig<AnimationClip>{"<Stem>"}` (`Cook/CLAUDE.md`).

## Playing

`PlayClip` binds every track once and plays the result as one `Timeline`, so the handle is an ordinary one: `Seek`, `ScopedTween`, `co_await` and cancel need no code of their own.

- **Paths:** `[child/<name>/]*component/<Type>/<property path>`. `child/<name>` is the first child of that name (compared as text), no `child/` part means `root`, `<Type>` is a registered component type, the rest a property path (`x`, `inner.depth`). The field must be **fixed** (held by value: not behind a list, map, optional or pointer) and of the track's kind (a `Rotation` track's is a `Quat`); a `Vec2` is animated whole by a `Vec2` track, never as `offset.x`.
- **A `Rotation` track interpolates the three angles, not the turns** (`QuatFromEulerDegrees` at the write): 350 to 370 is 20 degrees and 0 to 360 a whole circle, which a turn between two `Quat`s cannot say. Mixed layers take the mean per angle too, so two equal turns written with other angles do not blend to that turn.
- **A track that cannot be bound** (a bad path or type, a `readonly` or `hidden` field, no key) is one `LOG_ERROR` `Clip '<name>': track <i> ('<path>'): <why>` and is skipped; the rest plays and `ClipBindReport` counts both. A clip with no bound track completes at once.
- **The timeline:** each track holds its first key from time 0 (so a `Seek` before it still writes it); nothing writes after the last key. A `Bool` is a step whatever the `ease`.
- **A write** refuses `readonly`, `hidden` and a value outside the field's `range` (such a key, or an overshooting ease, is **dropped in silence**), then calls `IComponent::OnPropertyWritten(<top-level field>)`.
- **Lifetime:** a setter holds an `IntrusivePtr<IComponent>` per target, so a component removed or a node destroyed while the clip plays is written to harmlessly. The owner of the handle must not itself be a target component: nothing frees either until the tween ends.
- **`CheckClip`** is the binding without the play: one `ClipTrackFault` per track or sub-track `PlayClip` would skip, with the same text. Both call one resolution per kind, so they cannot drift.
- **No allocation after `PlayClip` returns** (nor after `ClipMixer::Play`, `SetWeight`, `Remove`), except that a `yoyo` makes its backward order once.

## Events

An event of `events` is `AnimationEvents::ClipEvent` (`ClipEvents.h`: `name`, `value`, `clip`, `node` as names, `clip` being `<embedded>` for the component's own `clip`; not the `AnimatorComponent`'s `AnimationClipEvent`), which code subscribes to. It is sent from a callback clip of the timeline: once when its time is passed, once per iteration of a `repeat`, at the mirrored time on a `yoyo`'s backward leg, except that a step past the walk budget skips iterations with their events and sounds (`Animation/CLAUDE.md`, rule 13); an event past the last key lengthens the clip. A handler may stop the clip.

- **Never on a `Seek`**: a seek is a look, the events at or before it count as fired.
- **A muted layer is silent**: a plain clip is always heard, a layer (its events, particles and sounds) only while it is alive and its weight is above 0.

## Nested clips

A `Clip` sub-track plays `clip` as a sub-`Timeline` of its parent's: every time of the nested clip is divided by `speed` when it is built. It is bound through **the same sink and root** as its parent, so its fields are written through the parent's layer (weight 0 mutes them and their events) and its paths resolve against the parent's root. Its `loop` plays one iteration; its `frameClass` is ignored; its events carry its own name.

- **No `length`:** `Timeline::Insert` cannot cut a sub-timeline, so the parent is as long as the latest end of its parts (`Duration()` does not know a nested one). A nested clip is a config name only: an embedded one would make `AnimationClip` hold itself.
- **Lookup** is `ReadClipConfig` at bind time, so a changed nested config is seen at the next play.
- **Limits** (`ClipLimits`): depth (`kMaxNestingDepth`) and one count per play (`kMaxNestedPerPlay`), so a fan-out and a clip naming itself are cut alike. A refused sub-track is one `LOG_ERROR`, counted in `ClipBindReport::subSkipped`; `CheckClip` reports the same.

## Particle sub-tracks

A `Particle` sub-track plays the `ParticleEmitterComponent` or `ParticleEmitter3DComponent` (the 2D one when a node holds both) of the node `target` (`child/<name>[/child/<name>]*`, empty is the root) inside `(start, start + length)`. It is one stretch (`Timeline::InsertStretch`) whose setter edge-triggers `Play()` and `Stop()`: a tween, not two callbacks, because a `yoyo`'s backward leg runs mirrored and a callback `Stop` would come before its `Play`. A hold before it makes a seek back stop the emitter.

- **A step that jumps the whole stretch** (a short `length`, a hitch; also on a backward leg) plays the emitter for its next update: a one-shot fires its burst, a looping one spawns what that update is due. Never on a `Seek`, nor from a muted layer.
- **A `Seek` into the stretch starts the emitter**, one to or past its end stops it ("never on a `Seek`" is the callbacks' rule). Weight 0 stops it too, a weight above 0 starts it again.
- **Stopped when the timeline dies**, however the clip ends: the setter's destructor stops an emitter it started. Never `Clear()` on the emitter: the live particles finish.
- `playOnStart` of an emitter defaults to true: an emitter a clip drives is authored `playOnStart="false"`.
- A target that does not resolve is one `LOG_ERROR`, skipped and counted in `subSkipped`.

## Sound sub-tracks

A `Sound` sub-track plays the file `target` on the `Sfx` bus from a callback at `start`, with the events' rules (never on a `Seek`, silent from a muted layer). The sound is loaded at bind time, so a frame never decodes. It has no length and the clip never stops it. A file that is missing or does not decode is one `LOG_ERROR`, skipped; `CheckClip` checks existence only.

## Mixing

`ClipMixer::Play` plays a clip as a **layer**: the same `Timeline` as `PlayClip`'s, but its setters hand the sample to a **channel** (one field of one component object) that writes the blend (two layers whose paths reach one field share its channel). The API contracts are in `ClipMixer.h`.

- **The blend:** a layer counts on a channel once it has handed a sample and while its weight is above 0; one whose clip ended keeps counting with its last sample until removed. None counts: the field keeps its value. One: its sample exactly. Several: `float`, `Vec2`, `Color` and each angle of a `Rotation` take the mean weighted and normalized by the weights, `bool` the value of the heaviest, a tie to the layer started later. A `Color` is rounded to the nearest and clamped to 0..255. A channel is recomputed after every sample and every change of a weight or removal, so whichever tween runs last leaves the right field; a field two layers write is written twice in a frame, and `OnPropertyWritten` hears both (each write is that of "A write" above).
- **Weights** are 0..1, anything else is refused. `Fade` is a tween of the weight in game time, not scaled by the clip's `SetSpeed`; `CrossFade` brings one layer to 1 and removes the others (start the incoming layer at 0).
- **Lifetime:** a component that owns the mixer and is the target of a clip is a cycle `owner -> mixer -> channel -> owner`, broken by `Clear()` in `OnDetached`, which never resets the pointer; `Remove` drops a layer's slots from the channels, so it leaves nothing behind. `OnPropertyWritten` and `onCancel` may call back into the same mixer.

## The component

`AnimationPlayerComponent` plays a clip on its own node and below: **either** a config named by `clipName` **or** the field `clip` written in the node file; the name wins when not empty. `playOnStart` (default true), `speed` (above 0, bounded by `kMinSpeed` / `kMaxSpeed`). Its methods are in the header.

- Its own clip is the layer with the **empty name** of one `ClipMixer` it holds for its whole life; `Stop()` removes **every** layer. Layers are started by code, never authored in a node file.
- **The cache:** the clip is read (an embedded one `Sanitized()`) at the first `Play` and kept until `clipName` or `clip` is written; a changed config file is not seen. A write of `speed` applies to the live handle.
- **What ends it:** `OnDetached` and disabling call `Clear()` on the mixer, which frees a clip whose track names the player's own node; enabling starts nothing.
- The methods are `BE_FUNCTION`, but `call_method` reaches no node's component.
- **`content_validate`** reads the config without logging and runs `CheckClip` against the node: each fault is an `Error` of the field `clipName` or `clip`; neither a name nor anything to play is a `Warning`.
- **In content** an instance overrides `clip` as any field; a save of a differing `clip` writes a patch of the changed fields, with `tracks` and `subTracks` whole, and loads back equal.
- There is no pause (speed is above 0), and a scene that is not active keeps its clips running (the tweens look at no scene).

## The clock of the animators (`ClipTrack.h`)

`ModelAnimator` (`Model/CLAUDE.md`) and `SkeletonAnimator` (`Skeleton2D/CLAUDE.md`) play a layer on one `ClipFadeTrack`: the clip's time, what `Play()`, `Stop()` and a seek do, and the cross-fade. A rule of playing is changed there, once; where a clip is at a time (wrap or hold) is `LoopedClipTime()` of `Animation/ClipTime.h`. The file is not about `AnimationClip`, and its names differ from `ClipTrack` of `AnimationClip.h`, a track of keys.

- It holds no pose: it knows a clip by index, the caller gives its duration, and sampling, mixing, masks, events and root motion stay with each player.
- **An interrupting fade** calls the player's `freeze` before any field changes: the picture to keep is computed from the running fade.

## The layers of an animated component (`AnimationLayers.h`)

`AnimatorComponent` and `SkeletonComponent` share it for their base clip and `layers`: the lookup by name, the fields a play writes, the checks of `content_validate`, the once-per-name record of unknown names and the clip times of a state dump. Their reflected layer structs and play options stay their own, so each keeps its content form.
