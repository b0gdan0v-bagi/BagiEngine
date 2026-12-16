# BagiDemo: the engine's demo scene

`BagiDemo` is an executable of the engine repository with an `IGame` of its own (`DemoGame`, name `Demo`, namespace `BECore::Demo`), no rules and no game state of its own. It starts on `DemoScene`, the engine's components, made to be browsed and changed in the editor, with `--board` on `BoardScene`, with `--physics` on `DemoPhysics` or with `--physics3d` on `DemoPhysics3D`; a dropdown in every scene switches between them, and so does the control API. It also shows the stress app's scenes ("The stress scenes"). It is **not a benchmark** (`BagiStress` is, `tools/stress/CLAUDE.md`), so it is free to change what it shows. How a game plugs into the engine: `src/Modules/Games/CLAUDE.md`.

## Running it

```bash
cmake --build --preset macos-debug --target BagiDemo DemoTests
build/macos-debug/bin/BagiDemo            # Game mode (config/ApplicationConfig.xml)
build/macos-debug/bin/BagiDemo --editor   # the editor on the scene; Ctrl+Shift+E switches
build/macos-debug/bin/BagiDemo --tutorial # the tour of the scene starts at once
build/macos-debug/bin/BagiDemo --board    # the board scene
build/macos-debug/bin/BagiDemo --physics  # the physics scene
build/macos-debug/bin/BagiDemo --physics3d  # the 3D physics scene (a GPU window)
```

The macOS app of the editor: `python3 tools/export/export.py build --project . --target BagiDemo --config release --app --chat --zip-name BagiEngine-macos-arm64.zip` (`tools/export/CLAUDE.md`).

The editor in a browser: `python3 tools/web/build_and_deploy.py --game BagiDemo --preset web-editor`, then `python3 tools/web/serve.py --root build/web-editor-dist --host 127.0.0.1`.

## The scene

A 1280 x 720 view. Each kind of thing sits under a group node (no components of its own), so the hierarchy reads as a list of features; the transforms under a group are scene positions, and `AddGlow` and `MultiplyGlass` are measured from the sprite they are nested under.

| Group | Nodes | Shows |
|-------|-------|-------|
| `Background` (layer -1) | `Sky`, `Stage`, `TweenStage` | quads on a lower layer |
| `Text` | `Title`, `Subtitle`, `WrappedText`, `*Caption` | outline, shadow, a second font family, a bold face, wrapping, Cyrillic; the captions name what stands above them |
| `Sprites` | `Gem`, `CrateStretched`, `ContainBox`, `Arrow`, `ArrowFlipped`, `AddBlend` / `AddGlow`, `MultiplyBlend` / `MultiplyGlass` | sprites by `spriteId`, the two fits, flip, the `Add` and `Multiply` blends |
| `Skeleton` | `Puppet` | a `SkeletonComponent`: clip `walk`, the layer `arm`. The file and picture are the engine's `assets/skeleton/`, not copied; the `Puppet*` sprites are rows of the demo's `TextureLibrary.xml` (not the `Puppet` of `DemoPhysics3D`) |
| `Shaders` | `SpriteDissolve`, `SpriteOutline`, `SpriteFlash`, `SpriteColour` / `SpriteGrayscale` | the four stock sprite materials (`Material/CLAUDE.md`). `Dissolve` is an inline looping clip that no toggle stops (a Save of a run takes its `material.x`), `Flash` is plain until a Burst: `DemoBindings.xml` calls `Play` of the first `AnimationPlayerComponent` of the scene, so `SpriteFlash` stays first in the file |
| `Tweens` | `SlidingStar`, `TurningRing`, `BobbingArrow` | `DemoTweenComponent`: move and turn there and back |
| `Particles` | `Fountain`, `Sparks` | a looping emitter, and a one-shot one that fires at the start and again on the action `DemoBurst` |
| `Bindings` | the node itself | `BindingsComponent` with `DemoBindings`: the game side of the `Animate` toggle in data (`Bindings/CLAUDE.md`) |
| `Panel` (layer 10) | the node itself | a `SceneView` canvas (it scales with the editor's viewport): the text field `NameField` (nothing answers it; near the top for a phone's keyboard), `Burst`, the `Animate` toggle, the `Emission` slider and its label; beside it `DemoControlsComponent` |
| `Tutorial` (layer 100) | the node itself | the screen of the tour (`Tutorial/CLAUDE.md`, "The screen"), empty until the tour runs |
| `SceneSwitcher` (layer 20) | the node itself | the scene dropdown ("The scene switcher") |

Moving a node does not move its caption.

## The board scene

The example of `src/Modules/BECore/Board/`: a board assembled in data that stands in for a tile game and a chess game. Zones are nodes below `Board` (a stack, rows, two grids of discards, a grid of squares, a ring), the item node files are in `config/nodes/`. `DemoBoardComponent` is the model and holds no position; the panel's two buttons step its script and start it over. `config/DemoBoardBindings.xml` (the node `BoardBindings`) is all that joins it to the board: it shows the view and brings the gestures of the board's `ItemGesturesComponent` back (lift, select, discard, move, capture). The bindings start at a scene update, so until a Play the editor shows the preview that the zones ask for (`previewCount`), not the model.

## The physics scene

2D physics (`src/Modules/Physics/CLAUDE.md`) as content, with no debug draw: the node `PhysicsField` is a field closed by the static boxes of `Walls`; `Obstacles` holds slanted planks (boxes), round pegs (spheres under a sprite), a capsule, a polygon (`Rock`) and a chain (`Bowl`); `Windmill` is a kinematic body that turns, its second blade a collider on a child node; `Pendulum` is a bob on a distance joint and `HangingChain` links on revolute joints, both started off the vertical and pushed by the balls. The engine renders no capsule, polygon, chain or joint, so those three nodes and the bob carry `DemoShapeComponent`. The panel has the button `PhysicsPortion`.

A left press on the field pours a portion of balls there, the button one near the top; they drop one at a time on the fixed steps, and past the cap the oldest goes. A ball starts at **whole units** of the field (the press is floored, a portion spreads by a table of whole offsets, no random numbers): the demo is compiled with floating-point contraction, so a computed place could differ by a bit between platforms and the simulation with it (`Physics/CLAUDE.md`, "Determinism").

## The 3D physics scene

`DemoPhysics3D` (3D physics as content, `Physics/Jolt/CLAUDE.md`; a field of 12 by 12 m): a static **mesh** terrain (`assets/models/demo_terrain.glb`: low hills and a ramp up to a shelf at the back, collided as the same model it draws), four wall boxes, a camera above with a shadow, and the node `PhysicsField3D`, the pointer target, holding them and the poured objects. `DemoPhysics3DFieldComponent` pours balls, crates, capsules and crystals (`nodes/Demo{Ball,Crate,Pill,Crystal}3D`, the last a **hull** of `demo_crystal.glb`). Two lamps, `PointLamp3D` (orange) and `SpotLamp3D` (cyan, aimed at the ramp), colour the terrain and the objects; the sun is the only shadow caster, local lights cast none.

- **The click** is the camera's ray through the pointer cut with the plane `y = groundHeight` (the terrain's height, not the starting one) and **floored to whole metres**, the objects starting at `spawnHeight` over it. The button pours at the ramp; the kinds cycle by tables of whole numbers.
- **The ball and the capsule are models** (`demo_ball.glb`, `demo_pill.glb`, written with the terrain's and the crystal's by `assets/make_physics_models.py`), since the engine has no sphere or capsule shape; their colliders are the exact shapes and do not read the renderer, so the script's radius moves the picture, not the reference. The terrain, the crate and the walls carry textures ("Content").
- **The camera opts in to the post chain** (`Scene/Spatial/CLAUDE.md`): ACES, a light bloom round the lamps, FXAA, a vignette and the colour table `assets/textures/demo_grade_lut.png` (a 256 x 16 strip written by `assets/make_grade_lut.py`, an authored look: a soft S curve, warm shadows, cool highlights). The stress scenes keep plain cameras.
- **The sky and the fog** are the node `Environment` (`EnvironmentComponent`, `Scene/Spatial/CLAUDE.md`): `assets/textures/demo_sky.hdr` (256 x 128, written by `assets/make_sky.py`) lights every surface in place of the sun's flat ambient and is the background; the fog distances are in the scene file's comment. `demo_sky.hdr.env` is generated and **committed**, so a build needs no cook step: after the script or `kEnvironmentCookVersion` changes run `BagiTextureCook tools/demo` and commit it (not the `.ktx2` it also writes). The sky's sun is opposite to the light of the node `Sun`; `DemoPhysics3DTest` holds the brightest texel to that light and the `.env` to the key of the `.hdr`.
- **`Puppet`**, a jointed figure roped to a gallows, is inline: joint paths start at the scene root.

## The scene switcher

Every scene of `config/SceneConfig.xml` ends with `<node ref="nodes/SceneSwitcher" />`, or there is no way out of it. The dropdown is in the screen document `assets/ui/demo_scene_switcher.ui.xml` and not in `elements` of the node file: its options are made while it runs, and inline elements are saved, so a Save would write them and turn the reference into an inline node. A choice is an action `DemoGame` answers, so it works only while the game is active.

## The stress scenes

`StressSprites`, `StressEntities`, `StressUi`, `StressPhysics`, `StressPhysics3D`, `StressCube`, `StressCubes`, `StressCrowd` and `StressRmlUi` are copies of the scenes of the same names in `tools/stress/config/SceneConfig.xml`, with a node `StressState` (a `StressStateComponent`), the panel and the switcher added; `StressRunComponent` stays on its `Run` node and, with the default settings, measures nothing. `StressEntities` also sets `markers` and `StressPhysics3D` `meshes`, so they draw here. `StressGame` is registered and never started: `config/GamesConfig.xml` names `Demo` the default.

- **The state is the scene's own:** the `StressStateComponent` makes the context that `FindStressContext` finds for the stress components (`tools/stress/CLAUDE.md`, "The arguments and the state"), so `StressGame::GetActive()` is null and nothing reads the stress flags or a page's `?stress-*` query. Its `count` is the number the scene starts with, small so a Debug frame stays fast; `DemoStressNames` (`DemoNames.h`) holds it and each scene's cap.
- **A scene that is left lets go of what runs outside it:** `DemoGame::SwitchScene` calls `Stress::ReleaseStressScene` for the scene it leaves, which cancels the tweens of `StressEntities` and removes its nodes and the RmlUi documents of `StressRmlUi` (contexts of a global runtime); the next update builds them again.
- **`StressUi` sets the string table's language** to the state's `language` (English), with the `stress.label.*` keys of the demo's `UIStrings.xml`.
- **Limits of a Save of a run**: `StressPhysics` and `StressPhysics3D` write the world's scale (3D: its room for bodies) and the shaken box's pose and speed into their fields, `StressCube` its turn into the `Field` transform, as `DemoTweenComponent` does. What the fields and scenes make (balls, sprites, cubes, the crowd, the RmlUi nodes) is not written.
- **The count has one setter, `DemoGame::SetStressCount`,** shared by the panel's slider and the control API: it writes the `count` field of the scene's `StressStateComponent` (`SetCount`, only while the game is active, `Games/CLAUDE.md`) up to the cap and moves the state version when the count differs; an inspector write of the field reaches the state but moves no version.
- **The panel** is the node `StressPanel` (layer 10, right of the dropdown): a label and a slider. `DemoStressPanelComponent` publishes `demoStressCount` and sets the slider's range to the shown scene's cap; `DemoGame` answers the slider's action `DemoStressCount`.
- **One row per scene, `DemoStressNames`:** `counted` is false for `StressCube` (one cube: no panel plate, no `count` in the state, no `set_count`); `needsRmlUi` marks `StressRmlUi`, which the file has in every build but `IsOffered` lists (dropdown, `get_state.scenes`, `switch_scene`) only where `STRESS_WITH_RMLUI` is defined; the web presets build none.
- **A renderer with no 3D** (headless) logs the engine's one error per 3D scene by design; a test gives it a `RecordingGpuDevice` (`GiveDevice()`).
- **The copies and their source:** BagiStress's `config/SceneConfig.xml` is the source of the scenes, and `tools/stress/assets/` of the copied files. `DemoStressDriftTest` compares them (but for what the demo adds: `StressState`, the two references, `markers` / `meshes`); a scene or node added to BagiStress fails there until the copy follows.

## Control API

`DemoGameControl` (`AsControllable()`, owned by `DemoGame`): state `{"scene", "scenes"}`, one action `switch_scene` per offered scene that does not show; while a counted stress scene shows also the state `{"count", "maxCount"}` (the scene's cap) and the action `set_count`. Both go through `DemoGame::SwitchScene`, which moves the state version; `SceneManager::SetActiveScene` past it moves none.

## The components (`src/Demo/Components/`)

The contract of each is on its class.

- **The script of `Sprites/Gem`** (`assets/scripts/demo_gem.luau`, `src/Modules/LuauHost/CLAUDE.md`) hops it on `DemoBurst`. Nothing moves before the first Burst: the scene's pictures rely on it. `DemoGemHopComponent` is its C++ twin, in no shipped scene; `BagiDemoEquivalence.gem` (`tests/equivalence/`) holds the two equal.
- **`DemoTweenComponent`** writes the transform as a change of what it added before (the delta rule), so an editor drag or a typed value is kept and the node moves around it; with `Animate` off the node stands without the addition. **Limit:** the transform is the node's one position, so a Duplicate, or a save of a run in the Game mode, while a tween runs takes the pose of that moment.
- **`DemoControlsComponent`** is the game side of the emission slider (`UI/CLAUDE.md`: a widget owns no state): the slider's action sets the rate of the emitter named by `emitterNode`, from which `demoEmission` follows. It stays C++ because the action's text is a number, which no formula makes of it. A lower rate restarts that emitter's schedule, or it would stay silent (`Particles/CLAUDE.md`, "The simulation"). The rest of the panel needs no code: `Burst`'s action is `Sparks`' `burstAction`, and `config/DemoBindings.xml` answers the `Animate` toggle with a state machine that owns `demoAnimate`: whoever wants the tweens on or off sends the toggle's action.
- **`DemoBoardComponent`**: the scripted model of the board scene, which also takes what a player asks for.
- **`DemoShapeComponent`** draws what the capsule, polygon and chain colliders of its node describe, and the rod of its distance joint, in a colour of its own.
- **`DemoPhysicsFieldComponent`** is the pointer target of the field and answers the button: it makes the balls from `nodes/DemoBall` and keeps their number under the cap.
- **`DemoPhysics3DFieldComponent`** is the same for the 3D field ("The 3D physics scene"); the scene's node files are `nodes/Demo*3D.xml`.
- **`DemoSceneSwitcherComponent`** fills the scene dropdown and publishes the shown scene's name for it.
- **`DemoStressPanelComponent`** is the game side of the count panel of the stress scenes ("The stress scenes").
- **`DemoTutorialComponent`** is the host of the tour `demoTour` (`config/DemoTutorial.xml`), the example of a game side of `src/Modules/BECore/Tutorial/`: a reflected view for the conditions, the event `DemoBurstEvent` it makes of the action `DemoBurst`, a situation that switches the tweens on and a rect it names around the fountain's spray.
- The names the XML shares with the code are in `DemoNames.h`.

## Content

- `config/`: `ApplicationConfig.xml` (the engine's file with `mode="Game"`), `GamesConfig.xml`, `SceneConfig.xml` and the node files of `nodes/` (content files: `tools/migrate/CLAUDE.md`), `TextureLibrary.xml`, `DemoBindings.xml` and `DemoBoardBindings.xml` (both registered for the cook in `DemoGame.cpp`), `DemoTutorial.xml` and `UIStrings.xml` (the words of the tour and of the panels, English and Russian). `nodes/DemoBall` is a ball of the physics scene.
- `assets/ui/demo_scene_switcher.ui.xml`: the screen of `nodes/SceneSwitcher`; `demo_stress_panel.ui.xml`: the screen of `nodes/StressPanel`; `stress_rmlui.rml` and `.rcss`: the panel of `StressRmlUi`, copies of BagiStress's. `assets/models/crowd_figure.glb`: the model of `StressCrowd`, a copy.
- `assets/textures/demo_crate.png` and `demo_wall.png` (`assets/make_physics_models.py`, which embeds the terrain's and the ball's pictures in their models too): the crate's and the walls' base colour under a white tint; textures clamp, so each covers a face once. `demo_grade_lut.png`: the camera's table.
- `assets/textures/demo_atlas.png`: the engine's own drawing, cells of 64 pixels; the transparent pixels are white, so a sprite of it cannot show `Multiply` (a quad does).

## Tests

- `DemoTests` (`tests/`): `DemoSceneFixture.h` is the shipped scene, sprite library and bindings (from the source folder: the test environment mounts no config of the demo) on a `RecordingRenderer` the size of the view, with clicks on the panel through `UIInput`; the configs are checked here and not in `BagiEngineTests`, which does not link the demo's classes. The `DemoGuide*Test` cases pin what the guide pages say of their example scenes (`docs/guide/examples/`). A component that changes a reflected field while it runs fails `DemoSaveTest`. `DemoReflectionStateTest` holds the shipped scene to `Reflection/Diff/CLAUDE.md`: a replay repeats `ReflectedHash`, and each component comes back from its changed fields and from the patch against a default one.
- `DemoPhysicsTest` and `DemoPhysics3DTest` run the shipped physics scenes under fixed steps with `--physics` or `--physics3d` on the command line, giving the field a loader of the node files in the source folder (the 3D one also a stand-in loader for `.png` textures); a refused body or shape is logged, so a clean log holds the content. The 3D one's renderer has a `RecordingGpuDevice` and an image decoder, so the scene draws once and the pointer picks.
- Both hold the scene to `tests/data/DemoPhysicsReference.txt` / `DemoPhysics3DReference.txt`, the bits of every body that can move after one portion and a run of fixed steps. Lines are replaced by hand **only when the scene changed on purpose** (its bodies, the ball's node file, how the field pours); any other miss is a changed build or math until shown otherwise (`Physics/CLAUDE.md`, "Determinism").
- `BagiDemoScenario.physics` (`tests/scenarios/physics.jsonl`) pours by the panel's button and compares the picture a while later with `references/physics.png`, with the tolerance of the title's: a changed scene retakes it, as `title.png` below.
- `DemoSceneSwitchTest` (in `DemoTests`) holds every shipped scene to having the switcher and switches there and back with clicks. `DemoStressScenesTest` holds the stress scenes of the file (a row, a state, the switcher each), the panel's slider, `set_count`, the scene with no count, the by-design 3D error and what a left scene lets go of.
- `BagiDemoControlSmoke` (`tests/demo_smoke.py`) is the engine's generic control smoke (`tools/control/tests/smoke.py`) with the demo's own scenarios over its scenes, the physics methods and the gem's script; `DemoGameControlTest` holds the control API; `DemoStressDriftTest` holds the copies to their source. `BagiDemoCookVerify` cooks the demo's content.
- `BagiDemoAppSmoke` (`tests/demo_app_smoke.py`, macOS, label `extended`) makes the demo's macOS app from the build, cooked, and runs it as another Mac would (`tools/export/CLAUDE.md`, "A game's app").
- `BagiDemoScenario.title` (`tests/scenarios/title.jsonl`) pins the title text written over `scene_set` and what the first frames draw: the screenshot is compared with `references/title.png` with a tolerance that absorbs another machine's anti-aliasing (macOS only) and fails a changed word; `bagi_play.py <exe> <file> --update` retakes it. `BagiDemoGuideScript.<name>` run the guide's Python (`docs/guide/scripts/`).
