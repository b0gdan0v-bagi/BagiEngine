# The sky, the light from it and the fog

You will run the demo's 3D scene with its sky, read the one node that makes it, change the sky's strength, turn and the fog from the editor, and learn how to make the same for a picture of your own. This is the lighting of a 3D scene that comes from the surroundings, not from a lamp.

You need the build from [Run the demo](run-the-demo.md), and a GPU window: 3D is drawn only by the Vulkan, the SDL GPU, the WebGPU and the WebGL renderers.

## What an environment is

One picture of the whole sky does three jobs:

- **The sky.** It is what you see behind the objects, where nothing is drawn.
- **The light from it.** A surface takes its colour from the sky around it: a wall that looks up is lit blue, a floor that looks at a warm ground band is lit warm. This replaces the single flat colour that the sun's `ambient` fields give, and a scene with an environment does not use those fields. A glossy surface also mirrors the sky.
- **The fog.** Far things fade into a colour of the air. The fog does not need a picture, and the sky is never fogged.

The picture is **equirectangular**: one image, twice as wide as it is high, that wraps the whole sphere of directions. Its middle looks along -Z, where a 3D camera looks by default, and its top row is straight up. Its colours are linear light and may be far above 1: a sun is a few tens of times brighter than the blue sky next to it, and that is what makes a bloom and a tonemap show it.

## Run the scene

<!-- command -->
```bash
cmake --build --preset macos-debug --target BagiDemo
build/macos-debug/bin/BagiDemo --physics3d
```

Look at three things. The balls and crates take blue from above and a warm tint from below. The far end of the field fades into a pale colour, which is the fog. And along the top edge of the picture there is a thin strip of the sky itself: the demo's camera looks down at the field, so it shows no more of the sky than that. Press the button to pour objects and watch the colours follow them. To see the whole sky, run the editor (below) and turn the camera up.

## The node that makes it

The environment is a component, `EnvironmentComponent`, on a node of its own. This is the demo's:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<node name="Environment">
  <components>
    <component type="EnvironmentComponent" environment="assets/textures/demo_sky.hdr" intensity="1" yawDegrees="0" showSky="true" skyIntensity="1" fogEnabled="true" fogDensity="0.028" fogHeightFalloff="0" fogBaseHeight="0" fogStartDistance="14">
      <fogColor r="206" g="223" b="246" a="255" />
    </component>
  </components>
</node>
```

The node is not placed: the component takes nothing from its transform. If a scene has several, the first one that is enabled and shown is used, as with the camera and the sun. What the fields do:

- `environment` is the path of the picture. Empty means no picture; the fog still works.
- `intensity` is how much light the picture gives. 0 gives none and the surfaces fall back to the flat ambient colour.
- `yawDegrees` turns the sky about the up axis, for the light and for the background together, so you can put the sun where you want it without touching the picture. A positive number turns the sky's +X toward -Z.
- `showSky` and `skyIntensity` say whether the sky is the background and how bright. They do not change the light, and `intensity` does not change the background, so you can have a dim fill under a bright backdrop or the opposite.
- `fogEnabled`, `fogColor`, `fogDensity`, `fogHeightFalloff`, `fogBaseHeight` and `fogStartDistance` are the fog. The density is per world unit at the base height: with the demo's numbers, the far wall of the field, 22 metres from the camera, takes a fifth of the fog's colour, and the field's near edge, 14 metres away, none. A height falloff above 0 makes the fog thin out as it rises. The colour is in the same bytes as any colour in a scene, and it is best chosen as the colour of the sky at the horizon.

The camera of the demo's scene tonemaps:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="Camera3DComponent" tonemap="Aces" exposure="1" bloomStrength="0.15" bloomThreshold="1" fxaa="true" lutTexture="assets/textures/demo_grade_lut.png" lutStrength="0.6" vignetteStrength="0.3" vignetteRadius="0.5" ambientOcclusionStrength="1" ambientOcclusionRadius="1" />
```

That matters for the sky. A camera with `tonemap="None"` writes the sky straight to the screen, and everything above 1 is cut to white, so a bright sun becomes a flat white disc. Give the camera a tonemap when the picture has a sun.

Two more things to know. A scene with no 3D object in it draws no 3D pass at all, so its background is the clear colour, not the sky. And the sky is drawn first, so every object covers it, and a see-through one blends over it.

## Change it in the editor

Open the editor on the scene and find the node:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --editor --physics3d
```

Press the **Scene** tab at the left edge and select `Environment` in the hierarchy. Turn `yawDegrees` to 90 and the colours the objects take from the sky move round them, but the shadow does not: the shadow belongs to the sun node's light, and the sky only turns the picture. Turn the editor's camera up toward the horizon and you see the sun of the picture move round the sky. Raise `fogDensity` to 0.1 and the field disappears into the fog. Set `skyIntensity` to 0.3 and the backdrop dims while the objects keep their light. Each field has a help text in the inspector that says its unit and range. Nothing is saved until you save.

Keep the sky's sun and the sun's light together if you want the picture to be believable. The demo does it by writing its sky with the sun opposite to the light's direction (below), and a test fails if they drift apart.

## Make your own sky

A sky source is a Radiance picture, a `.hdr` file of 2:1 shape and at most 8192 pixels wide, or a `.skybox.xml` file that names six square faces in the order of the OpenGL cube map (`px`, `nx`, `py`, `ny`, `pz`, `nz`). Put it under `assets/` of your content. The engine does not read it at run time; it reads a **cooked** file next to it, `<name>.hdr.env`, which holds the sky with its blurred copies for rough surfaces and the average light as nine numbers. The cook makes it:

<!-- command -->
```bash
cmake --build --preset macos-debug --target BagiTextureCook
build/macos-debug/bin/BagiTextureCook tools/demo
```

The folders on the command line are your content roots, and the cook goes through each `assets/` folder. It also cooks your pictures into `.ktx2` files, and it leaves a file alone while its source has not changed. Run it again after changing the picture, and before you export an app. A file that has no cooked `.env` is not an error of the app: the scene draws with the flat ambient colour, one error is logged that names the cook, and `content_validate` reports the same.

The demo's sky is written by a small script, `tools/demo/assets/make_sky.py`, so there is no photograph to license. Its constants name the sun's direction and the colours, and it writes the same bytes on every run:

<!-- command -->
```bash
python3 tools/demo/assets/make_sky.py
build/macos-debug/bin/BagiTextureCook tools/demo
```

For a real sky, take a picture from a free library. Poly Haven publishes high dynamic range skies under CC0, which asks nothing in return; a 1k or 2k `.hdr` is plenty for the light and a 4k for a sky that fills the screen. An app that commits one adds a row for it to `THIRD_PARTY_NOTICES.md` where the licence asks for it.

## Turn day into dusk

A scene can hold two skies and show a mix of them, so a time of day is one number. The example `docs/guide/examples/dusk` uses it: a day sky, an evening sky and one looping clip that goes from one to the other and back. Copy it into a folder of your own and give that folder to the demo:

<!-- command -->
```bash
mkdir -p $HOME/bagi-dusk
cp -r docs/guide/examples/dusk/config $HOME/bagi-dusk/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-dusk
```

In eight seconds the sky turns warm, the sun sinks and turns orange, the shadows grow long and the fog thickens; then it all runs back.

The two skies are two fields of the environment:

<!-- source: docs/guide/examples/dusk/config/SceneConfig.xml -->
```xml
<component type="EnvironmentComponent" environment="assets/textures/demo_sky.hdr" blendEnvironment="assets/textures/demo_dusk_sky.hdr" blendWeight="0" fogEnabled="true" fogDensity="0.01" fogStartDistance="12">
  <fogColor r="206" g="223" b="246" a="255" />
</component>
```

- `blendEnvironment` is a second sky, named and cooked like the first.
- `blendWeight` is its share, from 0 (the first sky alone) to 1 (the second alone). The background, the light on the surfaces and the reflections all follow it. Changing it costs nothing, so a clip can write it at every frame.

What a pair asks of you:

- Both pictures have the same size.
- `intensity`, `yawDegrees`, `showSky` and `skyIntensity` hold for both.
- A second sky that is missing or does not fit is left out: the scene shows the first alone and the log names the reason once.
- A blend fades two pictures, it does not move anything in them. A hard sun disc in both skies shows as two suns on the way, so give the evening sky a soft glow instead.

The blend changes the light of the sky only. The sun that casts the shadows is a node of its own, and the fog is three fields, so one [clip](animation-clips.md) on a node above them all drives the whole evening. Two of its tracks:

<!-- source: docs/guide/examples/dusk/config/SceneConfig.xml -->
```xml
<track path="child/Environment/component/EnvironmentComponent/blendWeight" kind="Float">
  <keys>
    <key time="0" ease="SineInOut" value="0" />
    <key time="8" value="1" />
  </keys>
</track>
...
<track path="child/Sun/component/TransformComponent/rotation" kind="Rotation">
  <keys>
    <key time="0" ease="SineInOut" value="-60" valueY="-59" valueZ="0" />
    <key time="8" value="-8" valueY="-140" valueZ="0" />
  </keys>
</track>
```

The `Rotation` track gives the sun three angles in degrees: `value` is how far it looks down (negative), `valueY` which way it points. The other tracks write the fog's colour and density, the sun's colour and intensity and the camera's exposure.

A clip is also a dial. When your app has a time of day of its own, a script on the same node can put the clip at that time with `Seek`, in seconds from the clip's start:

<!-- illustration: a script an app writes for its own clock; the example has none -->
```lua
local DayClock = {
    seconds = 6, -- where on the clip the day is: 0 noon, 8 dusk
}

function DayClock:update()
    self:component("AnimationPlayerComponent"):Seek(self.seconds)
end

return DayClock
```

## Darken corners and contacts

The light of the sky reaches every surface from all sides, even a corner or the floor under a crate, so objects can look pasted onto the ground. **Ambient occlusion** takes some of that light away where other geometry is close. A camera asks for it, as the demo's camera above does with its last two fields. `ambientOcclusionStrength` runs from 0 (off, the default) to 1. `ambientOcclusionRadius` says how far geometry reaches, in world units. `ambientOcclusionQuality` is `Low`, `Medium` (the default) or `High`: a higher one is smoother and costs more. It needs no tonemap.

It only dims the light of the sky (or the flat ambient colour). The sun, the lamps and what glows keep their light, so it shows most in shade. It knows only what the camera sees: something hidden or off the screen darkens nothing. See-through meshes and particles neither cast it nor take it.

## Depth of field

A camera can blur what is nearer and farther than the thing it looks at, as a lens does. It is off until you ask for it, and it is a part of the camera component, next to the bloom:

- `dofAperture` is the diameter of the lens in world units. A wider one blurs more, and 0 is off.
- `dofFocusDistance` is how far ahead of the camera the picture is sharp, in world units measured along the direction it looks.
- `dofFocusNode` names a node to keep sharp, by the node's `refId`. The focus then follows the node, and the camera, wherever they go. With no node, or with one behind the camera, `dofFocusDistance` is used.
- `dofMaxBlur` is the largest radius of the blur, as a share of the height of the picture, so it looks the same at every resolution. The engine limits how large it can be.

The camera needs a tonemap, as it does for the bloom: with `tonemap="None"` the fields do nothing. To pull the focus slowly from one thing to another, let a [tween](tween-and-timeline.md) in your code write `dofFocusDistance`, or move the node that `dofFocusNode` names. The sky counts as infinitely far, and billboard particles take the blur of what is behind them.

## Steady edges in motion

Thin things, such as leaves, grass and wires, can shimmer when they or the camera move: one frame a pixel hits them, the next it misses. **Temporal anti-aliasing** moves the camera by a part of a pixel at each frame and blends every picture with the ones before it, so edges and thin things are smooth and stay put. It is off until a camera asks for it:

- `taa` turns it on.
- `taaSharpness`, from 0 to 1, sharpens back some of the softness it adds. 0 leaves the picture as it comes.

The camera needs a tonemap, as it does for the bloom. When your code moves the camera to another place in one step, such as into a new room, call `CutHistory()` on the camera component then, or the old picture shows through the new one for a moment. A switch to another camera does this by itself. `fxaa` is a lighter way to smooth edges, but it does not stop thin things from shimmering. The two can be on together, and the picture is then blurred more.

## Motion blur

A film camera keeps its shutter open for a moment, so what moves leaves a streak. **Motion blur** does the same: what moved on the screen since the picture before is smeared along its way. A fast pan, a spinning wheel or a passing car then reads as motion and not as a row of jumps. It is off until a camera asks for it:

- `motionBlurStrength` turns it on. At 1 a streak is as long as what moved on the screen in 1/60 of a second, at 0.5 half as long, and above 1 it is exaggerated. 0 is off. The streak does not depend on how many pictures a second the device draws.
- `motionBlurMaxLength` is the longest streak, as a share of the height of the picture, so it looks the same at every resolution. The engine limits how large it can be.

The camera needs a tonemap, as it does for the bloom. What moves together with the camera stays sharp, such as the car the camera follows, while the road behind it streaks. Particles and see-through grass or leaves have no motion of their own: they are blurred as if they stood still, so one that moves with the camera gets a streak too. When your code moves the camera to another place in one step, call `CutHistory()` on it, as for the anti-aliasing above.

## Graphics for a weaker device

A 3D scene asks for its shadows, bloom, ambient occlusion, depth of field, temporal anti-aliasing, motion blur and the rest. A quality level (`low`, `medium` or `high`) says how much of that is drawn. A level only takes away, and it does not change your scene files. The engine's levels are data:

<!-- source: config/RenderQualityConfig.xml -->
```xml
<root desktop="High" android="Medium" ios="Medium" web="Medium">
  <low shadowCascades="1" shadowDistance="25" shadowResolution="512" bloom="false" fxaa="false" vignette="false" instanceDensity="0.5" renderScale="0.6" anisotropy="1" ambientOcclusion="false" depthOfField="false" temporalAa="false" motionBlur="false" screenReflections="false" fullTerrainDetiling="false" />
  <medium shadowCascades="2" shadowDistance="60" shadowResolution="1024" bloomLevels="4" renderScale="0.8" anisotropy="4" ambientOcclusionQuality="Low" screenReflections="false" fullTerrainDetiling="false" />
  <high />
</root>
```

The attributes of `root` are the level each platform starts with. `high` has no limits, so a desktop draws what the scene asks for. A lower level also draws the 3D picture smaller (`renderScale`, a share of the width and height) and scales it up over the screen. It looks softer, while the 2D scene and the interface stay sharp. `anisotropy` limits the filtering that keeps a surface sharp at a low angle: a camera asks for it with its field of the same name, and 1 is off. `modelLodSkip` (0 to 5) leaves out that many of the finest levels of detail of every model that has levels ([vegetation](vegetation.md) says how a model gets them); a model without levels is drawn as before. `ambientOcclusion="false"` turns the effect off, and `ambientOcclusionQuality` is the most a level works it out at. `screenReflections="false"` turns off the [screen-space reflections](screen-reflections.md). `fullTerrainDetiling="false"` hides the repeat of a terrain layer that asks for it (the material's `detile`) in a cheaper way, with two reads of its texture a pixel instead of three. To set your own starting levels or limits, put a `RenderQualityConfig.xml` in the `config` folder of your app. It replaces the engine's file whole, so copy all of it, and it is read at start.

To see a level without a device, pick it in the **Quality** list of the "..." menu of the Viewport toolbar; the **Preview** button in the toolbar ends it. An agent calls `render_quality_preview` with a `level` or a `platform` (`{"platform": "android"}`), and `{"level": "off"}` ends it. The preview changes only the picture of the running editor: it is saved nowhere, and a script still reads the level of the app.

To switch while the app runs, a script calls `bagi.quality.set("low")`, and `bagi.quality.get()` reads the level. The engine does not remember the choice between launches: keep it in `bagi.store` and set it again in `start`.

## When it does not look right

- **The sky is black or the clear colour.** The scene has no mesh or model in it, or `showSky` is off, or `skyIntensity` is 0, or the log says the environment is not used: it names the problem once.
- **The sky is white where the sun is, and a lot of it.** The camera has no tonemap, or the exposure is high.
- **The light looks flat.** The cooked file is missing, or `intensity` is 0.
- **A seam or a stretched top.** Nothing is wrong: a picture of the whole sphere is stretched at the poles, and a source that is not made for it shows it. Use a picture made for this.

The contracts behind this page, the file format and the exact formulas, are in `src/Modules/BECore/Renderer/Environment/CLAUDE.md` and `src/Modules/BECore/Scene/Spatial/CLAUDE.md`.
