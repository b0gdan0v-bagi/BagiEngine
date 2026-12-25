# A 2D skeleton

You will put a character made of parts into a 2D scene: a puppet that walks and waves at the same time, and a second one in armour that answers a click. Then you will read the few lines of C++ behind the click, and bring a character of your own from Spine or from Blender. Every block below is an excerpt of a real file (the example folder `docs/guide/examples/skeleton/`, the engine's sample skeleton in `assets/skeleton/`, or a file that a test runs), unless the text before it says what else it is.

You need the build from [Run the demo](run-the-demo.md). The importers at the end need Python 3.10 or newer.

## What a skeleton file holds

A skeleton is one file, `<name>.skeleton.xml`:

- **bones**, each with a parent: move a bone and everything below it goes along;
- **slots**, in drawing order, the first behind all the others: each sits on a bone and shows one picture at a time;
- **skins**: which pictures the slots can show. The `default` skin is always there, and another one replaces only what it names, so a new head is one small skin;
- **clips**: named animations that move the bones, swap the pictures and name moments.

The sample is a puppet. Some of its bones, and some of its slots:

<!-- source: assets/skeleton/puppet.skeleton.xml -->
```xml
<item name="root"/>
<item name="hip" parent="0" y="-90"/>
<item name="torso" parent="1" length="74" rotation="-90"/>
<item name="head" parent="2" length="70" x="74"/>
...
<item name="torso" bone="2" attachment="torso"/>
<item name="head" bone="3" attachment="head"/>
<item name="eyes" bone="3" attachment="open"/>
```

The file holds no picture and no path of one. A part names a **sprite**, and the sprite library of the app says which rectangle of which picture that is:

<!-- source: docs/guide/examples/skeleton/config/TextureLibrary.xml -->
```xml
<sprite name="PuppetLeg" texturePath="assets/skeleton/puppet.png">
  <srcRect x="8" y="8" w="72" h="192"/>
</sprite>
```

## Run the example

The skeleton and its picture are in the engine's `assets/`, so the demo finds them already. The example folder adds the scene and the sprite names. Copy it into a folder of your own and give that folder to the demo:

<!-- command -->
```bash
mkdir -p $HOME/bagi-skeleton
cp -r docs/guide/examples/skeleton/config $HOME/bagi-skeleton/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-skeleton
```

![A dark blue background with the title Click the knight, a puppet that walks and raises its arm on the left and a puppet in silver armour with a red crest on the right](img/skeleton.png)

The left puppet walks on the spot and waves. The right one, in the knight skin, stands and breathes. Both are the same skeleton. A click on the knight does nothing yet, because the demo has nothing that listens for it: [The C++](#the-c) is the listener.

## Look at the file

Start the editor on the same folder:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-skeleton --editor
```

Open **Files** from the `Assets` menu and double click `puppet.skeleton.xml` in `assets/skeleton`. A window about the file opens. Make it larger to see all of it:

- how many bones, slots, skins and clips the file has;
- a warning for every sprite the sprite library has no picture for;
- the clips with their lengths, and **Setup pose**, the skeleton with no animation;
- **Pause** and **Play**, and a slider that scrubs through the clip;
- the skins as check boxes, `default` always on: tick `knight`;
- the events the clip passed (choose `walk` to see `step`), and the skeleton itself.

While you edit, game time stands still, and the Viewport shows no puppets: a component draws its skeleton once the scene has been updated. The asset window plays anyway. Press Play in the toolbar to see the scene move.

## The component

A node shows a skeleton with a `SkeletonComponent`. It needs a `TransformComponent` for its place and a `RectComponent` for its box:

<!-- source: docs/guide/examples/skeleton/config/SceneConfig.xml -->
```xml
<component type="TransformComponent" x="90" y="70" />
<component type="RectComponent" width="160" height="280" />
<component type="SkeletonComponent" skeleton="assets/skeleton/puppet.skeleton.xml" clip="walk">
  <layers>
    <item name="arm" clip="wave">
      <bones>
        <item value="front-upper-arm" />
      </bones>
    </item>
  </layers>
</component>
```

The skeleton's origin, which for this puppet is between its feet, sits at the **bottom centre of the box**. The size of the box does not stretch the figure. The node's `TransformComponent` turns, scales and mirrors it about the pivot of the box, as it does a sprite: `scaleX="-1"` makes it face the other way, and with `pivotY="1"` on the box its feet stay put when you scale it.

`clip` is what the whole body does. It loops unless you write `loop="false"`, and `speed` makes it faster or slower. When the clip changes, the component **cross-fades** for `fade` seconds, so nothing jumps.

A **layer** plays a second clip on top. This one is called `arm` and plays `wave` while the body walks. A layer covers only what its clip moves. `bones` limits it further, to the named bones and everything below them, which matters when a clip of the whole body is put on a layer. A layer also has a `weight` from 0 to 1.

The knight is the same file with a skin, and it takes a click:

<!-- source: docs/guide/examples/skeleton/config/SceneConfig.xml -->
```xml
<component type="SkeletonComponent" skeleton="assets/skeleton/puppet.skeleton.xml" clip="idle">
  <skins>
    <item value="knight" />
  </skins>
</component>
<component type="ClickableComponent" actionName="PuppetClick" />
```

Skins are put on in order over `default`, and a later one wins: a hat and a sword are two skins. The `ClickableComponent` sends the action `PuppetClick` when the box is pressed, as on the [Input actions](input-actions.md) page.

A clip, skin or bone that the file does not have is one error in the log, and the rest still plays.

## Events

A clip can name moments. The walk of the sample names the two steps:

<!-- source: assets/skeleton/puppet.skeleton.xml -->
```xml
<item name="step" stringValue="front"/>
<item name="step" time="0.5" stringValue="back"/>
```

`time` is in seconds into the clip; without it the moment is the start. Each time the playing clip passes one, the component sends `SkeletonClipEventFired` with the event's name, the clip, the layer, the values written in the file and the node. An app plays the sound of a foot on it, and it stays in time with the picture at any `speed`.

With no C++ at all, a document of a `BindingsComponent` can react to it by name: `<binding on="SkeletonClipEventFired" when="event.event == 'step'" ...>` ([Input actions](input-actions.md) shows such a document).

## The C++

An app answers with a component of its own on the puppet's node. The engine's tests hold one for this page. The scene and the skeleton give the names:

<!-- source: tests/BECore/GuideSkeletonExample.h -->
```cpp
static constexpr auto click = "PuppetClick"_intern;
static constexpr auto step = "step"_intern;
static constexpr auto walk = "walk"_intern;
static constexpr auto idle = "idle"_intern;
```

It listens for the click and for the moments of the clips:

<!-- source: tests/BECore/GuideSkeletonExample.h -->
```cpp
void OnAttached() override {
    SubscribeInScene<InputEvents::ActionEvent, &GuidePuppetComponent::OnAction>(this);
    SubscribeInScene<SkeletonEvents::SkeletonClipEventFired, &GuidePuppetComponent::OnClipEvent>(this);
}
...
void OnAction(const InputEvents::ActionEvent& e) {
    if (e.action != GuidePuppetNames::click) {
        return;
    }
    if (const auto skeleton = GetNode().GetComponent<SkeletonComponent>()) {
        const bool walks = skeleton->_clip == GuidePuppetNames::walk;
        skeleton->Play(walks ? PoolString(GuidePuppetNames::idle) : PoolString(GuidePuppetNames::walk), {.fade = kFadeSeconds});
    }
}

void OnClipEvent(const SkeletonEvents::SkeletonClipEventFired& e) {
    // Every skeleton of the scene sends this event, so look at whose it is
    if (e.node == &GetNode() && e.event == GuidePuppetNames::step) {
        ++_steps;  // a game would play the sound of a foot here
    }
}
```

`Play()` cross-fades to the clip you name, and the component's `clip` now holds it, so its fields always say what plays. The same call takes a layer's name as its third argument. `Stop("arm"_intern)` ends the wave, and `SetLayerWeight("arm"_intern, 0.5f)` makes it half as strong.

The click is an action, so every component that listens for `PuppetClick` hears it. Give two puppets two names when they should answer apart.

This component lives in the test program, not in the demo, so do not add it to the example's scene. Write one like it in your app ([NEW_APP.md](../../NEW_APP.md)) and put it on the node next to the skeleton.

## Bring your own

The engine reads its own format only. Two converters write it, one from a Spine export and one from a glTF file. Try them on the tiny test files of the repository, which have no art. Write into the folder you made above:

<!-- command -->
```bash
mkdir -p $HOME/bagi-skeleton/assets/hero
python3 tools/skeleton/spine_import.py tools/skeleton/tests/fixtures/rig.json -o $HOME/bagi-skeleton/assets/hero/spine.skeleton.xml --sprite-prefix Spine
python3 tools/skeleton/gltf_import.py tools/skeleton/tests/fixtures/gltf_clips.glb -o $HOME/bagi-skeleton/assets/hero/blender.skeleton.xml --sprite-prefix Blender
```

Each prints the sprite names the skeleton draws. This is what the first of the two printed on the writer's machine:

<!-- illustration: the output of the first command above -->
```text
Spinearm
Spineparts/hand
Spinegold/arm
```

**Where the sprite names go.** Add each one, spelled exactly so, to the sprite library of your app (`TextureLibrary.xml`; in the editor, choose that file in Files and press **Add**) and give it the rectangle of its picture. Sprite names are shared by the whole app, so `--sprite-prefix` keeps two characters apart. Until then the file opens, the window warns about each missing sprite and that part is not drawn.

**What is lost.** The format has no constraints and no deforming of a mesh by keys. A converter does not drop anything in silence: each thing it cannot hold is one `warning:` line. A file it cannot read at all is one `error:` line and nothing is written. `--check` writes nothing and tells you by its exit code whether the file on disk differs from what the export gives now.

Neither converter has been tried on a real export yet: the tests use small files written by hand or by a script. Check the first character you convert against the original: the directions of the bones, the scale, the drawing order and the clips.

### From Spine

Export **JSON** (the binary export is not read), from Spine 3.8 to 4.2, and run `spine_import.py` on it. Bones, slots, skins, region and mesh attachments, weights, clips, draw order and events come over. IK, transform, path and physics constraints and deform keys are warned and dropped.

### From Blender

- Draw the rig **flat**, in the front view (X right, Z up), with one mesh object per part.
- A part follows its bones by vertex weights, or by being parented to a bone.
- Export **glTF Binary** (`.glb`) with **Custom Properties** on.

Custom properties of a part's object say what it is: `slot` and `attachment` (parts of one slot are its alternatives), `skin`, `sprite`, `order` (larger is nearer to the front), `hidden`, `blend`. Events are a custom property `events` of the action. The exact forms are in `tools/skeleton/CLAUDE.md`, section "glTF". `--scale` sets how many engine units a metre of Blender becomes; without it, 100. Shape keys, vertex colours and movement in depth are warned and dropped.

### Put it in the scene

Name your file in the scene, in place of the sample:

<!-- illustration: the attribute to change in your copy of the scene -->
```xml
<component type="SkeletonComponent" skeleton="assets/hero/blender.skeleton.xml" />
```

Then give it one of its own clips in `clip`; the file's window, opened from the Files panel, lists them. The layers and skins of the sample name parts of the puppet, so leave them out.

## What you did

You ran two puppets of one skeleton, looked at the file in the editor, laid a wave over a walk, put a skin on, heard the steps of the walk and switched clips on a click from C++, and you turned an export into the engine's format.

Next: [Back to the guide's index](README.md)
