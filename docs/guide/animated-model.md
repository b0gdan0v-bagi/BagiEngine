# An animated 3D model

You will take a model with animations from a `.glb` file and make it a character in a 3D scene: it walks, waves with its upper body, sends a named event at each step and answers a click. Then you will read the few lines of C++ that listen and switch the animation. Every block below is an excerpt of a real file: the example folder `docs/guide/examples/model/`, or a file that a test runs.

You need the build from [Run the demo](run-the-demo.md).

**3D is drawn only by the Vulkan, the SDL GPU, the WebGPU and the WebGL renderers.** The demo on a desktop uses Vulkan unless you say otherwise, and `--backend=sdl-gpu-api` picks SDL GPU. The browser build draws with WebGPU, else with WebGL. A headless app shows no 3D at all. The scene still runs there, and a click still finds the model.

## What a `.glb` gives you

A `.glb` is glTF 2.0 in one binary file. The engine reads:

- **meshes** and the **skeleton** that bends them, up to 128 joints per skin, with at most four joints moving a vertex;
- **clips**: named animations that move, turn and scale the joints and other nodes;
- of each **material**, the base colour, normal, metallic-roughness, occlusion and glow (emissive) maps, with their PNG or JPEG images inside the file, and the metallic, roughness, glow and occlusion-strength factors; `KHR_materials_emissive_strength` makes the glow brighter than a plain factor can.

Everything has to be inside the one file. A material's maps share the model's first set of texture coordinates (`texCoord` 0). A model that names only a glow map and no glow factor shows no glow: glTF's factor is black by default, so set `emissiveFactor` to white in the file.

A file that has something the engine cannot show still loads, with a **warning** that says what was left out: morph targets, a fifth joint on a vertex, texture coordinates outside 0 to 1, an image that is only linked. A file that would be wrong is **refused** with one line in the log: one that requires a glTF extension (mesh compression is one), one whose data is in a second file, a skin with more joints than the limit.

## Run the example

The example is a scene and no model, so give it one: the figure of the engine's stress program. Copy both into a folder of your own, under the name the scene asks for:

<!-- command -->
```bash
mkdir -p $HOME/bagi-model/assets/models
cp -r docs/guide/examples/model/config $HOME/bagi-model/
cp tools/stress/assets/models/crowd_figure.glb $HOME/bagi-model/assets/models/figure.glb
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-model
```

A figure made of boxes walks on the spot on a blue floor and waves with one arm. The line at the top is ordinary 2D, drawn over the 3D.

Your own model goes the same way: put the `.glb` into the `models` folder under your `assets` and name it in the scene. Its clips and joints have their own names, so change those in the scene too. The next section shows where to read the clip names. In an app of your own, `ctest` fails on a model under `assets` that the engine cannot load, and names the file.

## Look at the model

Start the editor on the same folder:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-model --editor
```

Open the **Asset Browser** from the `Assets` menu and double click `figure.glb` in `assets/models`. A window about the file opens. Make it larger to see all of it:

- how many meshes, joints, images and clips the file has;
- the warnings of the import, when there are any;
- the clips with their lengths, and **Rest pose**, the model with no animation;
- **Pause** and **Play**, and a slider that scrubs through the clip;
- the model itself. Drag on it to turn it.

The figure has three clips: `idle`, `walk` and `wave`. The window shows no joint names: take those from the tool the model was made in. This figure has, among others, `hips`, `spine`, `head`, `upperarm.R` and `thigh.L`.

While you edit, game time stands still, so the figure in the Viewport does not move. The asset window plays anyway. Press Play in the toolbar to see the scene move.

## The scene

A 3D scene needs a camera and, to look like more than a flat colour, a light. Both are nodes with a component:

<!-- source: docs/guide/examples/model/config/SceneConfig.xml -->
```xml
<component type="TransformComponent" y="1.6" z="4.2">
  <rotation x="-0.07088" y="0" z="0" w="0.99748" />
</component>
<component type="Camera3DComponent" fovYDegrees="40" />
...
<component type="DirectionalLightComponent" castShadow="true" shadowRadius="2.5" shadowResolution="1024" shadowBias="0.03" />
```

3D has Y up and units of its own; in this scene one unit is about a metre. The camera stands at its node and looks along the node's -Z: here from 4.2 in front, a little above the middle, tipped down. The light shines along the -Z of its own node. The `rotation` is a quaternion; in the editor you type angles instead.

The figure is a node with a `TransformComponent`, turned a little so that you see its legs swing, and a `ModelRendererComponent` that names the file:

<!-- source: docs/guide/examples/model/config/SceneConfig.xml -->
```xml
<component type="TransformComponent">
  <rotation x="0" y="0.30071" z="0" w="0.95372" />
</component>
<component type="ModelRendererComponent" model="assets/models/figure.glb" />
```

That alone shows the model in its rest pose. A name that does not load shows nothing, and the log says why.

## Play a clip

An `AnimatorComponent` on the same node plays the clips:

<!-- source: docs/guide/examples/model/config/SceneConfig.xml -->
```xml
<component type="AnimatorComponent" clip="walk">
  <layers>
    <item name="upper" clip="wave">
      <joints>
        <item value="spine" />
      </joints>
    </item>
  </layers>
```

`clip` is what the whole body does. It loops unless you write `loop="false"`, and `speed` makes it faster or slower. When the clip changes, the animator **cross-fades**: for `fade` seconds it blends from the old clip into the new one, so nothing jumps. This holds for a change from C++ and for one typed into the inspector while the app plays.

## Wave over the walk

A **layer** plays a second clip on top of the first. This one is called `upper` and plays `wave`. A layer changes only what its clip moves: `wave` moves the right arm and the head, so the legs and the left arm go on walking.

`joints` is the **mask** of the layer: it may only touch the joints named there and everything below them in the skeleton, here the spine, the head and the arms. `wave` moves nothing else, so this mask changes nothing today. It matters when you put a clip of the whole body on the layer: the mask keeps it above the waist. A layer also has a `weight` from 0 to 1, how much of it shows.

## Name a moment

The animator can tell you when a clip passes a moment:

<!-- source: docs/guide/examples/model/config/SceneConfig.xml -->
```xml
<events>
  <item clip="walk" time="0" event="step" />
  <item clip="walk" time="0.5" event="step" />
</events>
```

`time` is in seconds into the clip. The walk lasts one second and puts a foot down at its start and at its middle, so the animator sends `step` twice a second. Use it for the sound of a foot or a puff of dust, and it stays in time with the picture at any `speed`.

## Walking somewhere

This walk is made on the spot. Some clips instead carry the character forward. With `rootMotion="true"` the animator takes the sideways and forward movement of the model's root joint out of the pose and moves the node by it, so the character goes where its feet take it, loop after loop. `rootNode` names another node of the model when the root joint is not the one that travels. The figure of this page has no such movement, so the setting changes nothing for it.

## Click it

A `Clickable3DComponent` makes the model answer a press with a named action, like the pad of [Input actions](input-actions.md):

<!-- source: docs/guide/examples/model/config/SceneConfig.xml -->
```xml
<component type="Clickable3DComponent" actionName="FigureClick" />
```

You press the figure itself, in the pose it has at that moment: the engine tests a box around each joint, so a hit just beside the arm may count. The demo has nothing that listens for `FigureClick`, so a click changes nothing you can see until you write the listener. A script can tell that the press arrives: after a `step`, the control API call `scene_click` with `{"node": "Figure"}` answers with `takenBy` `node` ([The control API from Python](control-api.md)).

## The C++

An app answers with a component of its own on the figure's node. The engine's tests hold one for this page. The scene and the model give the names:

<!-- source: tests/BECore/GuideModelExample.h -->
```cpp
static constexpr auto click = "FigureClick"_intern;
static constexpr auto step = "step"_intern;
static constexpr auto walk = "walk"_intern;
static constexpr auto idle = "idle"_intern;
```

It listens for two events, the click and the moments of the clip:

<!-- source: tests/BECore/GuideModelExample.h -->
```cpp
void OnAttached() override {
    SubscribeInScene<InputEvents::ActionEvent, &GuideFigureComponent::OnAction>(this);
    SubscribeInScene<AnimationEvents::AnimationClipEvent, &GuideFigureComponent::OnClipEvent>(this);
}
...
void OnAction(const InputEvents::ActionEvent& e) {
    if (e.action != GuideFigureNames::click) {
        return;
    }
    if (const auto animator = GetNode().GetComponent<AnimatorComponent>()) {
        const bool walks = animator->_clip == GuideFigureNames::walk;
        animator->Play(walks ? PoolString(GuideFigureNames::idle) : PoolString(GuideFigureNames::walk), {.fade = kFadeSeconds});
    }
}

void OnClipEvent(const AnimationEvents::AnimationClipEvent& e) {
    // Every animator of the scene sends this event, so look at whose it is
    if (e.node == &GetNode() && e.event == GuideFigureNames::step) {
        ++_steps;  // a game would play the sound of a foot here
    }
}
```

`Play()` cross-fades to the clip you name, and the component's `clip` now holds it, so the animator's fields always say what plays. The same call takes a layer's name as its third argument; `Stop("upper"_intern)` ends the wave, and `SetLayerWeight("upper"_intern, 0.5f)` makes it half as strong. A clip or a layer that does not exist is one error in the log and changes nothing.

The click above is an action like any other, so every component that listens for `FigureClick` hears it. Give two figures two names when they should answer apart. The step event says which node sent it, in `e.node`.

This component lives in the test program, not in the demo, so do not add it to the example's scene. Write one like it in your app ([NEW_APP.md](../../NEW_APP.md)) and put it on the node next to the animator.

## Change the model in Blender

A model you edit in Blender can go into the app at every save. The editor takes the new file while it runs. This was tried with Blender 5.3.

**Install the panel**, once on a machine, from the engine's folder. On macOS:

<!-- command -->
```bash
/Applications/Blender.app/Contents/MacOS/Blender --background --python tools/artgen/model3d/blender_live.py -- --install
```

On Windows run the same with the path of `blender.exe`. In an app the script is under `engine/`. The command writes a small startup script into your Blender. It loads the panel from the engine's folder, so an update of the engine updates it too. The same command with `--uninstall` takes it out.

**Say which program checks a file.** The engine reads each new file before the app gets it, and any built app can do that. Put the full path of one into the file `local.json` in the folder `tools/artgen/`. The file is yours and not in git. Keep the other keys when it has some.

<!-- illustration: a file of your machine that is not in git, with your own path -->
```json
{"engineProgram": "/path/to/BagiEngine/build/macos-debug/bin/BagiDemo"}
```

**Link your `.blend`.** To try it on the figure of this page, start Blender, delete the start cube, import `figure.glb` (`File`, `Import`, `glTF 2.0`) and save a `.blend` wherever you like. Then press `N` in the 3D view, open the tab **Bagi**, press **Link to an app model** and choose `figure.glb` in the `assets/models` folder of your copy. A new name works too, for a model the app does not have yet. The dialog also offers a collection: then only that collection goes to the app, otherwise everything you see. Save the `.blend` to keep the link.

**Turn on Export on save** in the same panel. It is off until you do, and each `.blend` remembers it. Start the editor as above, change the model in Blender and save. The editor shows the new model without a restart, because it watches its files. It does so unless `fileWatch` of `ApplicationConfig.xml` is `Off`. **Export to app** does the same without a save.

A save does not make the model smaller. More triangles or a larger image than the art settings allow (`tools/artgen/model3d/export_settings.json`) is a warning in the panel. A file the engine refuses does not reach the app: the old model stays, and Blender says why. Your `.blend` is saved in every case.

The `.blend` remembers the app by the name of its folder, not by a path. On another computer, link it once more. A copy of the `.blend` keeps the link, so press **Unlink** in a copy you only experiment with.

**Keep track of the source.** A `.glb` does not say which `.blend` made it. So keep your `.blend` files in one folder, for example one that a cloud drive copies to your other computers, and say once on each computer where it is. From the engine's folder:

<!-- command -->
```bash
mkdir -p $HOME/bagi-blend
python3 tools/artgen/artgen.py source --root $HOME/bagi-blend
```

Save the `.blend` in that folder or below it. Every export now writes a small file beside the model, `figure.blendsource.json` for `figure.glb`. Commit it with the model. It names the `.blend` by its path inside your folder, so it means the same on every computer. A `.blend` from elsewhere still reaches the app, but Blender warns that nothing was recorded.

Before you change a model, ask where it came from. Give one `.glb` or a folder of them:

<!-- command -->
```bash
python3 tools/artgen/artgen.py source $HOME/bagi-model/assets/models
```

<!-- illustration: the command's answer, with the paths of one machine -->
```text
/Users/you/bagi-model/assets/models/figure.glb: figure.blend: the .blend is here and unchanged: /Users/you/bagi-blend/figure.blend
```

What the other answers mean:

- **has changed since that export:** the file was saved again, or your drive holds another version of it. Look at it before you export.
- **is not in the folder:** let your drive finish, or check which folder you gave.
- **this machine has no folder:** run the command with `--root`.
- **no record of a source:** no export has written one yet. Export from the `.blend` once.
- **cannot be understood:** the record file is broken. Export again.
- **the model was replaced after that export:** the `.glb` is not the one your `.blend` made. An export would write over it.
- **exported with unsaved changes:** the saved `.blend` may differ from what the app got. Save and export again.

## What you did

You looked into a `.glb`, put it into a 3D scene with a camera and a light, played a clip, laid a second one over the upper body, named two moments of the walk and made the figure take a click, all in one XML file. The C++ then stopped and started the walk.

Next: [Back to the guide's index](README.md)
