# BagiDemo: the engine's demo scene

`BagiDemo` is an executable of the engine repository with an `IApp` of its own (`DemoGame`, name `Demo`, namespace `BECore::Demo`), no rules and no game state of its own. It starts on `DemoShowcase`; `--catalog` (and `--tutorial`) starts on `DemoScene`, the engine's components, made to be browsed and changed in the editor, `--board` on `BoardScene`, `--physics` on `DemoPhysics`, `--physics3d` on `DemoPhysics3D`, `--meadow` on `DemoMeadow`, `--terrain` on `DemoTerrain`; a dropdown in every scene switches between them, and so does the control API. It also shows the stress app's scenes. It is **not a benchmark** (`BagiStress` is, `tools/stress/CLAUDE.md`). `DemoGame::AgentsEditContent()` is true: a chat of its editor gets the content hint.

## Running it

```bash
cmake --build --preset macos-debug --target BagiDemo DemoTests
build/macos-debug/bin/BagiDemo            # Play mode, on the showcase (a GPU window)
build/macos-debug/bin/BagiDemo --catalog  # the components; --editor edits it (Ctrl+Shift+E switches)
build/macos-debug/bin/BagiDemo --tutorial # the tour of the catalog starts at once
build/macos-debug/bin/BagiDemo --board    # also --physics, --physics3d, --meadow, --terrain (a GPU window)
build/macos-debug/bin/BagiDemo --catalog --telemetry=<folder>  # the telemetry channel, below
```

The macOS app of the editor: `export.py build --project . --target BagiDemo --config release --app --chat` (`tools/export/CLAUDE.md`). The editor in a browser: preset `web-editor` (`tools/web/CLAUDE.md`).

## The scene

`DemoScene`. Each kind of thing sits under a group node with no components, so the hierarchy reads as a list of features; the transforms under a group are scene positions (`AddGlow` and `MultiplyGlass` are measured from their sprite). Moving a node does not move its caption.

- `Text`: the fonts, styles and Cyrillic. `Sprites`: `spriteId`, fits, flip, blends. `Tweens`: `DemoTweenComponent`. `Particles`: a looping emitter and a one-shot one that the action `DemoBurst` fires again.
- `Skeleton` (`Puppet`): the file and picture are the engine's `assets/skeleton/`; the `Puppet*` sprites are rows of the demo's `TextureLibrary.xml`.
- `Shaders`: the stock sprite materials (`Material/CLAUDE.md`). `Dissolve` is an inline looping clip that no toggle stops (a Save of a run takes its `material.x`). `SpriteFlash` **stays first in the file**: `DemoBindings.xml` calls `Play` of the first `AnimationPlayerComponent` of the scene, and `Flash` is plain until a Burst.
- `Panel`: a `SceneView` canvas, so it scales with the editor's viewport. Nothing answers the text field `NameField`; it sits near the top for a phone's keyboard.
- `Feedback` and `Consent` are the engine's screens (`Telemetry/CLAUDE.md`, "The form", "Consent screen") behind the panel's `FeedbackButton` and `PrivacyButton`. `--telemetry=<folder>` makes `DemoGame` open the channel on that folder, and `Consent` then asks. Without it the channel stays closed and the buttons only log a warning; a headless or manual-clock run is suppressed. Only a build with a receiver sends (`cmake/CLAUDE.md`, "The telemetry receiver"); its page needs no flag.
- `Bindings` runs `config/DemoBindings.xml` (`Bindings/CLAUDE.md`); `Tutorial` is the screen of the tour, empty until it runs (`Tutorial/CLAUDE.md`, "The screen").

## The board scene

The example of `src/Modules/BECore/Board/`, a board assembled in data that stands in for a tile game and a chess game: zones are nodes below `Board`, the item node files are in `config/nodes/`, `DemoBoardComponent` is the model and `config/DemoBoardBindings.xml` is all that joins it to the board. Until a Play the editor shows the zones' preview (`previewCount`), not the model.

## The physics scene

2D physics (`src/Modules/Physics/CLAUDE.md`) as content, with no debug draw: the node `PhysicsField`, walled by static boxes, with obstacles of the collider shapes, a kinematic `Windmill` and joints. The engine renders no capsule, polygon, chain or joint, so those nodes carry `DemoShapeComponent`. A left press or the panel's button `PhysicsPortion` pours balls. A ball starts at **whole units** of the field: the demo is compiled with floating-point contraction, so a computed place could differ by a bit between platforms and the simulation with it (`Physics/CLAUDE.md`, "Determinism").

## The 3D physics scene

`DemoPhysics3D` (`Physics/Jolt/CLAUDE.md`): a static **mesh** terrain collided as the model it draws, walls, two coloured lamps, the sun as the only shadow caster, and the node `PhysicsField3D`, the pointer target, which `DemoPhysics3DFieldComponent` pours objects into (`nodes/Demo*3D.xml`).

- **The ball and the capsule are models** (`assets/make_physics_models.py`): the ball's panels are a texture of its model, and the engine has no capsule shape; their colliders are exact and do not read the renderer.
- **The camera opts in to the post chain** (`Scene/Spatial/CLAUDE.md`), with the colour table of `assets/make_grade_lut.py`, and to ambient occlusion. The stress scenes keep plain cameras.
- **The sky and the fog** are the node `Environment`: `assets/textures/demo_sky.hdr` (`assets/make_sky.py`) is the background and the ambient light, the sky's sun opposite to the light of the node `Sun`. `demo_dusk_sky.hdr` of the same script is for `docs/guide/examples/dusk`. The `.hdr.env` files are generated and **committed**, so a build needs no cook step: after the script or `kEnvironmentCookVersion` changes, run `BagiTextureCook tools/demo` and commit it (not the `.ktx2` it also writes).
- **`Puppet`**, a figure roped to a gallows, is inline: joint paths start at the scene root.

## The meadow scene

`DemoMeadow`: a field of `ModelScatterComponent`s (`Scene/Spatial/CLAUDE.md`, "Scattered models") under the sky of the 3D physics scene, with a camera that circles by `DemoOrbitComponent`, so that levels of detail, flat pictures and the fade happen on screen. The models are those of the stress scene `vegetation` (`tools/stress/assets/make_vegetation_models.py`).

- **The panel drives what is below the node `Meadow`** (`DemoMeadowComponent`): grass and flowers. The `Trees` are a field beside it, outside the camera's circle and with no draw limit, so they stay on the horizon whatever the sliders say.
- **It is made to be looked at, not measured:** what a field costs is the stress scene `vegetation`.

## The terrain scene

`DemoTerrain` (`src/Modules/BECore/Terrain/CLAUDE.md`): two tiles side by side with a road across their border, balls resting on the collider and a camera that circles.

- **`assets/make_terrain.py` writes the land**: height maps, weight maps, layers, the road's model and the tile node files `nodes/DemoTerrain*.xml`, so the road and the `strips` come from one line. Change the script, not its output; the `.material.xml` files are by hand.
- **The balls are dropped on a flat place** the script levels for them, so that they stay there.
- **The road is wet and reflects** (`rendering-module.md`, "Screen-space reflections"): the script writes its puddles as a roughness map, and the camera has the reflections on. The lamp posts (`nodes/DemoRoadLamp`, `assets/terrain/lamp.material.xml`) are what it shows. They are low on purpose: the reflection of a high head falls past the narrow road from where the camera circles. They are placed by hand from the road's line.
- **Decals** (the node `Decals`, `Scene/Spatial/CLAUDE.md`, "Decals"): paint, cracks and oil on the road, stains and a sticker on the ground, with the pictures and material files of `assets/make_decals.py`. Their nodes are placed by hand from the road's line: one that moves in the script leaves its marks behind. The balls and the water take none.

## The showcase scene

`DemoShowcase`, the first scene of `config/SceneConfig.xml` and the app's choice with no flag (`DemoGame::GetSceneName`), is made to look good, not to be browsed: four people play mahjong in a dim room under one lamp, and `DemoOrbitComponent` on the camera circles the table. There is no 2D but the switcher. Units are metres, the table's middle is the origin and the floor is y = 0; a chair and its player share the transform of their seat.

- **The models are made in Blender**, `showcase_*.glb`: the room, the table, one chair the scene places four times, one model per player with its one clip (the skin, the phone and the smoke are part of it) and the hookah. The `.blend` and its generator scripts are the owner's, outside git; the faces of the tiles are the Mahjong game's `tiles.png` and the phone's screen a shot of BagiMatch3, both the owner's own work. A changed model is exported again and checked with `BagiDemo --check-model=<file>`; `DemoShowcaseTest` holds the sizes the scene counts on.
- **The props are generated** (`tools/artgen/model3d/CLAUDE.md`): the bookshelf, cabinet, radio, vase, clock, screen, plant, side table, teapot, thermos, stick box, teacup, ashtray and lantern. Each is a light copy of the generator's raw file: welded, decimated, unwrapped again, its colour, roughness and normals baked. They are about 1 m in their longest side with the origin in the middle, so the node scales them and lifts them onto what they stand on.
- **Only a directional light casts a shadow** (`Scene/Spatial/CLAUDE.md`), so the lamp is two lights: `LampShadow` straight down for the shadow and `LampSpot` for the fall-off into the dark. `CoalGlow` (with `HookahSmoke` above it) and `PhoneGlow` stand where the models put the coal and the phone: moving a player means moving them; so does `LanternGlow` with the lantern, whose paper glows by itself (a light inside lights no outer face).
- **The hookah's hose is a live rope** (`RopeComponent` on the node `Hookah`, `Physics/Jolt/Rope/CLAUDE.md`) over the bone chain of `showcase_hookah.glb`; the clip `Hose` baked into that file is not played. East and South hand the mouthpiece to each other, so their two clips are one cycle: the same length, speed 1, both started with the scene. **To re-time a hand-over**, move the `takeHose` event of the animator of the player who takes it to the moment the two hands meet; `DemoHoseHandOverComponent` then gives the rope that player's pin of its `hands`, over the rope's `switchSeconds`.
- **The table, the floor and capsules on the smokers' joints** (`HoseColliders`) are colliders for the hose alone. Where an arm or a leg makes it snag, shrink or drop a capsule rather than move a hand.
- **The arms are solved in Blender and baked per frame:** a two-bone IK whose elbow bends down and out, with the table and the wall of tiles as obstacles the arm is lifted over ahead of time; a hand no clip moves keeps its place on the table while the body leans. The engine has no IK (todo `animation-ik-3d`).
- **The coal's smoke** is the 3D emitter of `HookahSmoke` over `CoalGlow`; its sprite is written by `assets/make_smoke.py`.
- **The mouth's smoke is puffs on bones of the smoker's model:** they are part of the model, timed with its clip, and a clip moves no alpha, so a puff grows, drifts and shrinks away. A puff is three nested shells of one alpha, so it thins out toward its edge and waits inside the head between puffs. Each vertex of a puff belongs to its puff's bone alone: a triangle across two puffs is a streak between them as soon as they part. It has a little emission of its own: lit by the lamp alone it reads as a grey stone.
- **Clip names come from the export:** Blender's glTF exporter names a clip after its NLA track (an active action exports as `Animation`), and `AnimatorComponent` finds it by that name.

## The scene switcher

Every scene of `config/SceneConfig.xml` ends with `<node ref="nodes/SceneSwitcher" />`, or there is no way out of it. The dropdown is in the screen document `assets/ui/demo_scene_switcher.ui.xml` and not in `elements` of the node file: its options are made while it runs, and inline elements are saved, so a Save would write them and turn the reference into an inline node. A choice is an action `DemoGame` answers, so it works only while the app is active.

## The stress scenes

The `Stress*` scenes are copies of those of the same names in `tools/stress/config/SceneConfig.xml`, with a node `StressState` (a `StressStateComponent`), the panel and the switcher added; `StressRunComponent` stays and, with the default settings, measures nothing. `StressEntities` sets `markers` and `StressPhysics3D` `meshes`, so they draw here. `StressGame` is registered and never started (`config/AppsConfig.xml`).

- **The copies and their source:** BagiStress's `config/SceneConfig.xml` is the source of the scenes, and `tools/stress/assets/` of the copied files. `DemoStressDriftTest` compares them (but for what the demo adds); a scene added to BagiStress fails there until the copy follows.
- **The state is the scene's own:** `StressStateComponent` makes the context that `FindStressContext` finds, so `StressGame::GetActive()` is null and nothing reads the stress flags or a page's `?stress-*` query. Its `count` is small so a Debug frame stays fast (`DemoStressNames` in `DemoNames.h` holds it and the caps).
- **A scene that is left lets go of what runs outside it:** `DemoGame::SwitchScene` calls `Stress::ReleaseStressScene`, which cancels the tweens of `StressEntities` and removes the RmlUi documents of `StressRmlUi` (contexts of a global runtime); the next update builds them again.
- **Limits of a Save of a run:** `StressPhysics` and `StressPhysics3D` write the world's scale (3D: its room for bodies) and the shaken box's pose and speed, `StressCube` its turn into the `Field` transform. What the scenes make (balls, sprites, cubes, the crowd, RmlUi nodes) is not written.
- **The count has one setter, `DemoGame::SetStressCount`,** shared by the panel's slider and the control API: it works only while the app is active, caps the value and moves the state version when the count differs; an inspector write of the field moves none.
- `StressCube` has no count (no panel plate, no `count` in the state, no `set_count`). `StressRmlUi` is offered (dropdown, `get_state.scenes`, `switch_scene`) only where `STRESS_WITH_RMLUI` is defined.
- **A renderer with no 3D** logs one line per 3D scene, Info in a headless run, else an Error; a test gives it a `RecordingGpuDevice` (`GiveDevice()`).

## Control API

The state and actions are on the class `DemoGameControl`. A switch goes through `DemoGame::SwitchScene`, which moves the state version; `SceneManager::SetActiveScene` past it moves none.

## The components (`src/Demo/Components/`)

The contract of each is on its class; the names the XML shares with the code are in `DemoNames.h`.

- **The script of `Sprites/Gem`** (`assets/scripts/demo_gem.luau`, `src/Modules/LuauHost/CLAUDE.md`) hops it on `DemoBurst`. Nothing moves before the first Burst: the scene's pictures rely on it. `DemoGemHopComponent` is its C++ twin, in no shipped scene; `BagiDemoEquivalence.gem` (`tests/equivalence/`) holds the two equal.
- **`DemoTweenComponent`** writes the transform as a change of what it added before (the delta rule), so an editor drag or a typed value is kept and the node moves around it; with `Animate` off the node stands without the addition. **Limit:** the transform is the node's one position, so a Duplicate, or a save of a run in the Play mode, while a tween runs takes the pose of that moment.
- **`DemoOrbitComponent`** and **`DemoSpinComponent`** ignore `Animate` and follow no delta rule. They are C++ because a clip writes floats and a rotation is a quaternion.
- **`DemoControlsComponent`**, the app side of the emission slider, stays C++: the action's text is a number. The rest of the panel needs no code.
- **`DemoTutorialComponent`** is the host of the tour `demoTour` (`config/DemoTutorial.xml`), the example of an app side of `src/Modules/BECore/Tutorial/`.

## The map document

The example of an app's own document (`src/Widgets/AppDocuments/CLAUDE.md`), for an app to copy: a grid of tiles the editor opens (File menu, or `editor_command` `document.open` with `demomap/pond`), with its panel, undo and Save. No scene of the demo reads a map. In `src/Demo/Documents/`:

- `DemoMap` is the data and its file (`assets/maps/<name>.txt`, one line per row), plain code of every build, as a game's own loading of a level is. A name is `[a-z0-9_]` only, so it never leaves the folder.
- `DemoMapDocument` and `DemoMapPanelModel` are editor code, wholly under `#if BE_WITH_EDITOR`; the module links `RuntimeModule` for them.
- The document is its own viewport tool: the map is drawn over the scene, fitted to the target; the left button paints the brush, the right one erases. A stroke changes the map at once and becomes one step at its release, so a cancelled one leaves nothing to redo. Save, fill, clear and a jump of the history end it first, and an undo in the middle of it takes back the stroke alone.
- The model only shows: the buttons of `config/panels/DemoMapPanel.xml` name the document's own commands and `document.save`, which the editor runs.
- A new map has no saved point before its first Save, so closing it asks.

## Content

- `config/ApplicationConfig.xml` is the engine's file with `mode="Play"`. `DemoBindings.xml` and `DemoBoardBindings.xml` are registered for the cook in `DemoGame.cpp`. `UIStrings.xml` holds the words of the tour and of the panels, English and Russian.
- `assets/ui/stress_rmlui.rml` / `.rcss` and `assets/models/crowd_figure.glb` are copies of BagiStress's.
- A texture named by a component's `material` clamps, so `demo_crate.png` and `demo_wall.png` cover a face once (a `.material.xml` texture can repeat, a `.glb` one repeats by default). In `demo_atlas.png` the transparent pixels are white, so a sprite of it cannot show `Multiply` (a quad does).

## Tests

- `DemoTests` (`tests/`): `DemoSceneFixture.h` is the shipped scene, with `--catalog` added to its command line, so a case sees `DemoScene` unless it names another; it reads configs from the source folder (the test environment mounts no config of the demo). The demo's configs are checked here, not in `BagiEngineTests`, which does not link its classes.
- `DemoGuide*Test` pin what the guide pages say of their example scenes. A component that changes a reflected field while it runs fails `DemoSaveTest`.
- The physics tests hold the scenes to `tests/data/DemoPhysicsReference.txt` / `DemoPhysics3DReference.txt`, the bits of every body that can move. Lines are replaced by hand **only when the scene changed on purpose**; any other miss is a changed build or math until shown otherwise (`Physics/CLAUDE.md`, "Determinism").
- The scenarios `physics.jsonl` and `title.jsonl` of `tests/scenarios/` (`BagiDemoScenario.*`) compare screenshots with its `references/` (`title.png` macOS only): a changed scene retakes a picture with `bagi_play.py <exe> <file> --update`.
- `BagiDemo` does not declare `CONTROL_SERVER`: in a release build without the editor it has no control API, so its control smoke, scenarios, `BagiDemoEquivalence.*`, `BagiDemoGuideScript.*` and `BagiDemoAppSmoke` are not registered there and `BagiDemoControlRefused` is (`tools/control/CLAUDE.md`). Every Debug build keeps them.
- `BagiDemoWindowsPlaySmoke` (Windows, label `extended`, `TIMEOUT` of a full release build) makes the game's zip with the real `export.py --config release --app --play` (a release build in `build/export/`) and runs it as a friend's PC would: empty PATH, no SDK, its user folder in a temp folder. It also starts with the Vulkan driver hidden, on the SDL renderer (set to software: the NVIDIA OpenGL driver crashes when the Vulkan loader lists no driver). Every line is read from stderr: `engine.log` lags. Skipped without a desktop, `slangc` or a Vulkan loader to ship. `--zip` takes a zip that exists.
- `BagiDemoAppSmoke` (macOS, label `extended`) makes the demo's macOS app from the build and runs it as another Mac would, with no Vulkan driver (`tools/export/CLAUDE.md`, "An app's macOS app").
