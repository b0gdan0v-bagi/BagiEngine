# Animation clips

You will put a coloured badge on a scene and make it pulse from a file, with no C++. The same file will change its colour, flip an arrow, send a named event, shake the badge with a second clip, throw sparks and play a short blip. All of that sits on one line of time that you edit as text. Every block below is an excerpt of a real file, the example folder `docs/guide/examples/clips/`, so you can open the files next to this page.

You need the build from [Run the demo](run-the-demo.md) and the habit of the overlay folder from [Your first scene](first-scene.md). [A tween and a timeline](tween-and-timeline.md) comes first if you want to know what runs underneath: a clip is played as one of its timelines.

## What a clip is

A **clip** is a file of **tracks**. A track names one field of one component and gives it **keys**: at this second, this value. The engine moves the field from key to key along a curve, the **ease** of the key, the same curves as in the tween page. A clip also has **events** (a named moment that your app can hear) and **sub-tracks** (another clip, a particle effect or a sound that starts at a second of this clip).

A tween moves one value there and back. A clip moves many fields of many nodes on one line of time, and it is data: a designer edits the file and nobody compiles anything.

Clips run on the game's time, like tweens. A paused app stands still and a test that steps the clock by hand steps the clips.

## Run the example

Copy the example into a folder of your own and give that folder to the demo:

<!-- command -->
```bash
mkdir -p $HOME/bagi-clips
cp -r docs/guide/examples/clips/config docs/guide/examples/clips/assets $HOME/bagi-clips/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-clips
```

![A dark background with the title A badge on a clip and a teal square in the middle, with an orange arrow pointing left on it and a few small stars around the arrow](img/clips-mid.png)

(The picture is taken with `python3 tools/docs/guide_shots.py --only clips-mid`: it is the frame at 1.25 seconds.) The badge is a square that pulses for two seconds, over and over. At one second it is biggest and teal, its arrow has just turned round, and the sparks fly. A short blip plays at that moment too. If you hear nothing, your machine may have no sound device: the demo asks for the sound all the same, and the test of the page reads that request.

The example has two clip files and the scene that uses them:

- `docs/guide/examples/clips/config/SceneConfig.xml`: the scene, with the node `Badge`;
- `docs/guide/examples/clips/config/DemoClipPulse.xml`: the main clip, two seconds long;
- `docs/guide/examples/clips/config/DemoClipWobble.xml`: a small clip that the first one starts;
- `docs/guide/examples/clips/assets/sounds/Blip.wav`: the blip. It is a copy of `tests/BECore/AudioData/mono-blip.wav`, a 0.2 second sound made for a test of the engine.

## The node that plays it

A clip is played by an `AnimationPlayerComponent` on a node. It plays the clip on its own node and on the nodes below it, so the clip's paths start at the node that holds the component:

<!-- source: docs/guide/examples/clips/config/SceneConfig.xml -->
```xml
<node name="Badge">
  <components>
    <component type="TransformComponent" x="560" y="280" />
    <component type="RectComponent" width="160" height="160" />
    <component type="QuadRendererComponent">
      <color r="60" g="120" b="220" a="255" />
    </component>
    <component type="AnimationPlayerComponent" clipName="DemoClipPulse" />
  </components>
...
    <node name="Mark">
      <components>
        <component type="TransformComponent" x="32" y="32" />
        <component type="RectComponent" width="96" height="96" />
        <component type="SpriteRendererComponent" spriteId="DemoArrow" />
      </components>
    </node>
```

From `docs/guide/examples/clips/config/SceneConfig.xml`. The badge is a coloured quad. The arrow, `Mark`, is a child of it. `clipName="DemoClipPulse"` says which file to play: the name of a file in `config/`, without `.xml`. Give the name of your clip the name of your app in front of it, as a node file has, because an app's file wins over an engine file of the same name.

You can also write the clip inside the scene, as a `<clip>` child of the component, when it belongs to one node only. A name wins when both are there. The component starts the clip when its scene loads (`playOnStart`, true by default) and plays it with `speed` 1; a `speed` of 2 plays it twice as fast.

## The tracks

Here are three of the four tracks: the size, the colour and the arrow. (The fourth is the size's `y`, the same as `x`.)

<!-- source: docs/guide/examples/clips/config/DemoClipPulse.xml -->
```xml
<Clip loop="true">
  <tracks>
    <track path="component/TransformComponent/scaleX" kind="Float">
      <keys>
        <key time="0" ease="QuadOut" value="1"/>
        <key time="1" ease="QuadIn" value="1.5"/>
        <key time="2" value="1"/>
      </keys>
    </track>
...
    <track path="component/QuadRendererComponent/color" kind="Color">
      <keys>
        <key time="0" ease="SineInOut"><color r="60" g="120" b="220" a="255"/></key>
        <key time="1" ease="SineInOut"><color r="40" g="190" b="160" a="255"/></key>
        <key time="2"><color r="60" g="120" b="220" a="255"/></key>
      </keys>
    </track>
...
    <track path="child/Mark/component/SpriteRendererComponent/flipX" kind="Bool">
      <keys>
        <key time="0" on="false"/>
        <key time="1" on="true"/>
      </keys>
    </track>
```

From `docs/guide/examples/clips/config/DemoClipPulse.xml`. Read the first track:

- `path` is where the field is: `component/<Type>/<field>` on the node the clip plays on, or `child/<name>/component/<Type>/<field>` on a child, as the arrow's track does. The field has the name it has in the scene file, here the `scaleX` of the transform. The field must hold one plain value: a number, a flag, a colour, a point or a turn, not an item of a list.
- `kind` is the kind of the value: `Float`, `Vec2` (a point), `Color`, `Bool` or `Rotation` (a turn in 3D). A key reads only what its kind needs: `value` for a `Float`, `on` for a `Bool`, a `<color>` child for a `Color`.
- `time` is in seconds from the start of the clip. The badge is 1 at the start, 1.5 at one second and 1 again at two.
- **`ease` is the curve of the stretch that starts at that key.** The first stretch, from 0 to 1 second, runs along `QuadOut`: it rushes up and slows down near the top. The second runs along `QuadIn`: it starts slowly and falls faster. The last key's `ease` is not used, as nothing follows it. Half a second in, the badge is at 1.375, not 1.25, because `QuadOut` is already three quarters of the way there.

A `Bool` has no way between: it is a **step**. The arrow's `flipX` is `false` until the key at one second and `true` after it, whatever `ease` says. A `Color` track blends red, green, blue and alpha one by one. The colour track goes from the blue of the node to teal at one second and back to blue at two, along `SineInOut` both ways. At half a second the colour is half way: 50, 155, 190.

A `Rotation` track turns a node in 3D, for example `component/TransformComponent/rotation` of the sun of a 3D scene. Its keys hold three angles in degrees: `value` about X (up and down), `valueY` about Y (round) and `valueZ` about Z (roll). Each angle moves on its own, as a number does: from 350 to 370 is a small step of 20 degrees, and from 0 to 360 is a whole circle.

Two keys at one time make a step for any kind: the later one wins from that time on.

The clip's attributes say how it repeats. `loop="true"` runs it until it is cancelled, which is what the example does. `repeat="3"` runs it three times, and `yoyo="true"` makes every second run go backwards, so a `repeat="2" yoyo="true"` clip plays forward and then back and stops where it began.

## An event

An event is a named moment of the clip that an app can hear:

<!-- source: docs/guide/examples/clips/config/DemoClipPulse.xml -->
```xml
  <events>
    <event name="Peak" time="1" value="1"/>
  </events>
```

From the same file. When the clip's time reaches one second, the engine sends `Peak`, with the number `1`, the name of the clip and the name of the node. It sends it once in each round of a `loop` or a `repeat`, and on a `yoyo`'s way back at the mirrored second. The example sends it and nothing listens: an app that wants to do something at the top of the pulse, such as a score or a camera shake, listens in code. How is in `src/Modules/BECore/Clips/CLAUDE.md`, section "Events". A jump of the clip to a later time, with `Seek` from code, is a look and sends no event that it passes.

## A clip inside a clip

A **sub-track** starts something at a second of the clip. The first kind is another clip, by the name of its file:

<!-- source: docs/guide/examples/clips/config/DemoClipPulse.xml -->
```xml
  <subTracks>
    <subTrack kind="Clip" clip="DemoClipWobble" start="1" speed="2"/>
```

From the same file. `start` is the second of the main clip at which the small one begins. `speed="2"` plays it twice as fast: the small clip is one second long, so it runs from 1 to 1.5. It is what the file says:

<!-- source: docs/guide/examples/clips/config/DemoClipWobble.xml -->
```xml
<Clip>
  <tracks>
    <track path="component/TransformComponent/x" kind="Float">
      <keys>
        <key time="0" ease="SineInOut" value="560"/>
        <key time="0.5" ease="SineInOut" value="584"/>
        <key time="1" value="560"/>
      </keys>
    </track>
  </tracks>
</Clip>
```

From `docs/guide/examples/clips/config/DemoClipWobble.xml`. Its paths mean the same node as the main clip's, so it writes the `x` of the badge: 560, out to 584 and back. At double speed it lasts half a second of the main clip's time, so a quarter second after it starts, at 1.25, it is at its middle, 584. A small clip like this is written once and used in many clips. A clip can start a clip that starts a clip, up to four deep. A clip that names itself is stopped by that limit.

## Sparks and a sound

The other two kinds of sub-track play things that are not fields:

<!-- source: docs/guide/examples/clips/config/DemoClipPulse.xml -->
```xml
    <subTrack kind="Particle" target="child/Sparks" start="1" length="0.75"/>
    <subTrack kind="Sound" target="assets/sounds/Blip.wav" start="1" volume="0.8"/>
  </subTracks>
</Clip>
```

From the same file.

**A particle sub-track** plays the `ParticleEmitterComponent` (in a 3D scene the `ParticleEmitter3DComponent`) of the node in `target` from `start` for `length` seconds. `target` is the way down from the node that plays the clip, `child/Sparks` here; an empty `target` is that node itself. The emitter plays while the clip is between 1 and 1.75 seconds: it starts when the clip enters that stretch and stops when it leaves it, and the sparks already in the air finish their flight. In a `loop` it plays in each round.

The emitter in the scene must not start by itself, or it would fly before the clip says so. So it has `playOnStart="false"`:

<!-- source: docs/guide/examples/clips/config/SceneConfig.xml -->
```xml
    <node name="Sparks">
      <components>
        <component type="TransformComponent" x="80" y="80" />
        <component type="RectComponent" width="0" height="0" />
        <component type="ParticleEmitterComponent" playOnStart="false">
```

From `docs/guide/examples/clips/config/SceneConfig.xml`. This is a rule of the particle sub-track: the emitter is the clip's. Take the `playOnStart="false"` out and the sparks fly from the first frame, until the clip stops them at 1.75 seconds.

**A sound sub-track** asks for the sound file in `target` at `start`, on the effects bus, at a `volume` from 0 to 1. The file is loaded when the clip starts, so no frame waits for the file to be read. The sound has no length and the clip does not stop it: if the clip is cancelled while the blip plays, the blip plays to its end. The path is the one that `AudioSourceComponent` takes, a file below `assets`.

Both kinds follow the rules of the events: once in each round of a `loop`, and a jump with `Seek` sends no sound. A jump into the sparks' stretch does start the sparks, because a particle effect has no state to look at, and a jump to or past its end stops them.

## Several clips at once

One component can play more than one clip, each as a **layer** with a weight from 0 to 1. Two clips that write the same field are blended by their weights. A layer with weight 0 is silent: it writes no field and sends no event, no sparks and no sound. Code starts the layers (`PlayLayer`, `FadeLayer`, `CrossFade` of the component); a node file cannot, so the example has one clip. Mixing is in the section "Mixing" of `src/Modules/BECore/Clips/CLAUDE.md`.

## When a path is wrong

A clip is content, and content can have a typo. The engine does not stop for it. Say the arrow were called `Marc` in the clip and the emitter `Spark`. The demo starts all the same, and the log has one error for each track that could not be bound:

<!-- illustration: the two errors that the demo wrote for a copy of the example with the child names mistyped in the clip; the writer's own run -->
```text
Clip 'DemoClipPulse': track 3 ('child/Marc/component/SpriteRendererComponent/flipX'): there is no child 'Marc'
Clip 'DemoClipPulse': sub-track 1 ('child/Spark'): there is no child 'Spark'
```

The track that did not bind is skipped, and the rest of the clip plays: the badge still pulses. A file that cannot be read at all (not XML, an unknown ease, a time that is not a number) is refused whole, with one line in the log.

You do not have to run the app to find such a typo. `content_validate` of the control API (the page on the control API says how to call it) checks the scene as a whole and writes nothing, and it follows a clip's tracks and sub-tracks, the clips inside them and the sound files. For the copy with the typos it answers two findings of the `AnimationPlayerComponent` of `Badge`, with the same texts as the log. The example itself gives none.

## Change it

Open `$HOME/bagi-clips/config/DemoClipPulse.xml`, change it and run the third command of "Run the example" again: a clip is read when it starts, so a change shows at the next run.

- Change `ease="QuadOut"` of the first key of `scaleX` to `Linear`. The badge grows at an even speed.
- Replace `loop="true"` with `repeat="2" yoyo="true"`. The badge pulses forward, then backward. `Peak`, the sparks and the blip come twice: at one second and again on the way back, at three.
- Take `playOnStart="false"` out of the `Sparks` node in the scene, and watch the sparks fly from the first frame.
- Change `start="1"` of the sound to `0.5`. The blip comes half a second before the top of the pulse.

## What it does not do yet

A clip cannot be paused: its `speed` is above 0. A clip keeps running when its scene is not the one on the screen. A sound sub-track has no bus of its own, and the control API cannot yet call a method of the component on a node of a scene, so you cannot start a layer or jump a clip from a Python script. The editor has no timeline for clips yet: you edit the file as text.

The limits that a file meets are in `ClipLimits` of `src/Modules/BECore/Clips/AnimationClip.h`: 256 tracks, 4096 keys on a track, 256 events and 32 sub-tracks in a clip, a path of 256 bytes at most. A file over a limit is refused with a line that says which.

## What you did

You put a node with an `AnimationPlayerComponent` on a scene and played a clip of two seconds on it: a scale and a colour moved along their curves, a flag stepped, an event was sent, a second clip shook the badge, an emitter flew for a stretch and a sound was asked for, all from two XML files. You changed the curves and the repeat by editing them, and saw what a mistyped path leaves in the log.

The exact rules, with the reasons, are in `src/Modules/BECore/Clips/CLAUDE.md`; the test that pins the numbers of this page is `tools/demo/tests/DemoGuideClipTest.cpp`.

Next: [Config and reflection](config-and-reflection.md), how a class and its fields reach the XML, the inspector and the control API.
