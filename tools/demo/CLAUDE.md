# BagiDemo: the engine's demo scene

`BagiDemo` is an executable of the engine repository with an `IGame` of its own (`DemoGame`, name `Demo`, namespace `BECore::Demo`), no rules and no game state of its own. It starts on `DemoShowcase`, a scene made to look good ("The showcase scene"); `--catalog` (and `--tutorial`) starts on `DemoScene`, the engine's components, made to be browsed and changed in the editor, `--board` on `BoardScene`, `--physics` on `DemoPhysics`, `--physics3d` on `DemoPhysics3D`; a dropdown in every scene switches between them, and so does the control API. It also shows the stress app's scenes ("The stress scenes"). It is **not a benchmark** (`BagiStress` is, `tools/stress/CLAUDE.md`). How a game plugs into the engine: `src/Modules/Games/CLAUDE.md`. `DemoGame::AgentsEditContent()` says the demo's content is the task, so an agent in a chat of its editor gets the content hint, not the neutral one.

## Running it

```bash
cmake --build --preset macos-debug --target BagiDemo DemoTests
build/macos-debug/bin/BagiDemo            # Game mode (config/ApplicationConfig.xml), on the showcase (a GPU window)
build/macos-debug/bin/BagiDemo --catalog  # the scene of the components; --editor edits it (Ctrl+Shift+E switches)
build/macos-debug/bin/BagiDemo --tutorial # the tour of the catalog starts at once
build/macos-debug/bin/BagiDemo --board    # the board scene
build/macos-debug/bin/BagiDemo --physics  # the physics scene
build/macos-debug/bin/BagiDemo --physics3d  # the 3D physics scene (a GPU window)
```

The macOS app of the editor: `export.py build --project . --target BagiDemo --config release --app --chat` (`tools/export/CLAUDE.md`).

The editor in a browser: preset `web-editor` (`tools/web/CLAUDE.md`).

## The scene

A 1280 x 720 view. Each kind of thing sits under a group node (no components of its own), so the hierarchy reads as a list of features; the transforms under a group are scene positions (`AddGlow` and `MultiplyGlass` are measured from their sprite).

| Group | Nodes | Shows |
|-------|-------|-------|
| `Background` (layer -1) | `Sky`, `Stage`, `TweenStage` | quads on a lower layer |
| `Text` | `Title`, `Subtitle`, `WrappedText`, `*Caption` | outline, shadow, a second font family, a bold face, wrapping, Cyrillic; the captions name what stands above them |
| `Sprites` | `Gem`, `CrateStretched`, `ContainBox`, `Arrow`, `ArrowFlipped`, `AddBlend` / `AddGlow`, `MultiplyBlend` / `MultiplyGlass` | sprites by `spriteId`, the two fits, flip, the `Add` and `Multiply` blends |
| `Skeleton` | `Puppet` | a `SkeletonComponent`: clip `walk`, the layer `arm`. The file and picture are the engine's `assets/skeleton/`; the `Puppet*` sprites are rows of the demo's `TextureLibrary.xml` |
| `Shaders` | `SpriteDissolve`, `SpriteOutline`, `SpriteFlash`, `SpriteColour` / `SpriteGrayscale` | the four stock sprite materials (`Material/CLAUDE.md`). `Dissolve` is an inline looping clip that no toggle stops (a Save of a run takes its `material.x`), `Flash` is plain until a Burst: `DemoBindings.xml` calls `Play` of the first `AnimationPlayerComponent` of the scene, so `SpriteFlash` stays first in the file |
| `Tweens` | `SlidingStar`, `TurningRing`, `BobbingArrow` | `DemoTweenComponent`: move and turn there and back |
| `Particles` | `Fountain`, `Sparks` | a looping emitter, and a one-shot one that fires at the start and again on the action `DemoBurst` |
| `Bindings` | the node itself | `BindingsComponent` with `DemoBindings`: the game side of the `Animate` toggle in data (`Bindings/CLAUDE.md`) |
| `Panel` (layer 10) | the node itself | a `SceneView` canvas (it scales with the editor's viewport): the text field `NameField` (nothing answers it; near the top for a phone's keyboard), `Burst`, the `Animate` toggle, the `Emission` slider and its label; beside it `DemoControlsComponent` |
| `Tutorial` (layer 100) | the node itself | the screen of the tour (`Tutorial/CLAUDE.md`, "The screen"), empty until the tour runs |
| `SceneSwitcher` (layer 20) | the node itself | the scene dropdown ("The scene switcher") |

Moving a node does not move its caption.

## The board scene

The example of `src/Modules/BECore/Board/`: a board assembled in data that stands in for a tile game and a chess game. Zones are nodes below `Board`; the item node files are in `config/nodes/`. `DemoBoardComponent` is the model and holds no position; two buttons step its script or restart it. `config/DemoBoardBindings.xml` (the node `BoardBindings`) is all that joins it to the board: it shows the view and brings the gestures of `ItemGesturesComponent` back. Until a Play the editor shows the zones' preview (`previewCount`), not the model.

## The physics scene

2D physics (`src/Modules/Physics/CLAUDE.md`) as content, with no debug draw: the node `PhysicsField` is a field closed by the static boxes of `Walls`; `Obstacles` holds slanted planks, round pegs (spheres under a sprite), a capsule, a polygon (`Rock`) and a chain (`Bowl`); `Windmill` is a kinematic body that turns; `Pendulum` is a bob on a distance joint and `HangingChain` links on revolute joints, both started off the vertical and pushed by the balls. The engine renders no capsule, polygon, chain or joint, so those three nodes and the bob carry `DemoShapeComponent`. The panel has the button `PhysicsPortion`.

A left press on the field pours a portion of balls there, the button one near the top; they drop one at a time on the fixed steps, and past the cap the oldest goes. A ball starts at **whole units** of the field (the press is floored, a portion spreads by a table of whole offsets): the demo is compiled with floating-point contraction, so a computed place could differ by a bit between platforms and the simulation with it (`Physics/CLAUDE.md`, "Determinism").

## The 3D physics scene

`DemoPhysics3D` (3D physics as content, `Physics/Jolt/CLAUDE.md`; a field of 12 by 12 m): a static **mesh** terrain (`assets/models/demo_terrain.glb`, collided as the model it draws), four wall boxes, a camera above with a shadow, and the node `PhysicsField3D`, the pointer target, holding them and the poured objects. `DemoPhysics3DFieldComponent` pours balls, crates, capsules and crystals (`nodes/Demo{Ball,Crate,Pill,Crystal}3D`, the last a **hull** of `demo_crystal.glb`). Two lamps, `PointLamp3D` (orange) and `SpotLamp3D` (cyan, at the ramp) colour them; the sun is the only shadow caster.

- **The click** is the camera's ray through the pointer cut with the plane `y = groundHeight` (the terrain's height, not the starting one) and **floored to whole metres**, the objects starting at `spawnHeight` over it. The button pours at the ramp; the kinds cycle by tables of whole numbers.
- **The ball and the capsule are models** (`demo_ball.glb`, `demo_pill.glb`, written by `assets/make_physics_models.py` with the terrain's and the crystal's): the engine has no sphere or capsule shape; their colliders are exact and do not read the renderer.
- **The camera opts in to the post chain** (`Scene/Spatial/CLAUDE.md`): ACES, a light bloom round the lamps, FXAA, a vignette and the colour table `assets/textures/demo_grade_lut.png` (`assets/make_grade_lut.py`). The stress scenes keep plain cameras.
- **The sky and the fog** are the node `Environment` (`EnvironmentComponent`, `Scene/Spatial/CLAUDE.md`): `assets/textures/demo_sky.hdr` (256 x 128, written by `assets/make_sky.py`) lights every surface in place of the sun's flat ambient and is the background; the fog distances are in the scene file's comment. `demo_sky.hdr.env` is generated and **committed**, so a build needs no cook step: after the script or `kEnvironmentCookVersion` changes run `BagiTextureCook tools/demo` and commit it (not the `.ktx2` it also writes). The sky's sun is opposite to the light of the node `Sun`; `DemoPhysics3DTest` holds the brightest texel to that light and the `.env` to the key of the `.hdr`.
- **`Puppet`**, a jointed figure roped to a gallows, is inline: joint paths start at the scene root.

## The showcase scene

`DemoShowcase`, the first scene of `config/SceneConfig.xml` and the game's own choice with no flag (`DemoGame::GetSceneName`), is made to look good, not to be browsed: a hilled island in a sea of mist that `DemoOrbitComponent` on the camera circles in a minute. Its 3D nodes are top level, the island's middle is the origin and each prop stands at the height of `island_height(x, z)` of the script (hand-written positions).

- **The models are the engine's own work**, written by `assets/make_showcase_models.py` (standard library, the same bytes every run; the writer is `make_physics_models.py`'s): `showcase_*.glb`. The pine and the rock are node files (`nodes/ShowcasePine`, `ShowcaseRock`) referenced with a position override; the metal ball is `demo_ball.glb` with `assets/materials/ShowcaseChrome.material.xml`, the character `crowd_figure.glb`.
- **The 2D layer** over the 3D: `Caption` (a `SceneView` canvas: the title and the hint, `demo.showcase.*`), the `Fireflies` emitter, the `Puppet` skeleton and the switcher.
- **The light:** the sun is the one shadow (opposite to the sky's sun, as in `DemoPhysics3D`); three local lights: a warm one at the lantern that flickers by a clip that never goes dark, a warm one before the hut's window and a cyan spot on the spinning crystal. The mist is a plane the fog fades into the horizon's colour; the camera's far plane must reach its edge, or the sky's brown lower half shows.

## The scene switcher

Every scene of `config/SceneConfig.xml` ends with `<node ref="nodes/SceneSwitcher" />`, or there is no way out of it. The dropdown is in the screen document `assets/ui/demo_scene_switcher.ui.xml` and not in `elements` of the node file: its options are made while it runs, and inline elements are saved, so a Save would write them and turn the reference into an inline node. A choice is an action `DemoGame` answers, so it works only while the game is active.

## The stress scenes

`StressSprites`, `StressEntities`, `StressUi`, `StressPhysics`, `StressPhysics3D`, `StressCube`, `StressCubes`, `StressCrowd` and `StressRmlUi` are copies of the scenes of the same names in `tools/stress/config/SceneConfig.xml`, with a node `StressState` (a `StressStateComponent`), the panel and the switcher added; `StressRunComponent` stays on its `Run` node and, with the default settings, measures nothing. `StressEntities` also sets `markers` and `StressPhysics3D` `meshes`, so they draw here. `StressGame` is registered and never started: `config/GamesConfig.xml` names `Demo` the default.

- **The state is the scene's own:** the `StressStateComponent` makes the context that `FindStressContext` finds (`tools/stress/CLAUDE.md`, "The arguments and the state"), so `StressGame::GetActive()` is null and nothing reads the stress flags or a page's `?stress-*` query. Its `count` is small so a Debug frame stays fast; `DemoStressNames` (`DemoNames.h`) holds it and the caps.
- **A scene that is left lets go of what runs outside it:** `DemoGame::SwitchScene` calls `Stress::ReleaseStressScene` for the scene it leaves: it cancels the tweens of `StressEntities` and removes the RmlUi documents of `StressRmlUi` (contexts of a global runtime); the next update builds them again.
- **Limits of a Save of a run**: `StressPhysics` and `StressPhysics3D` write the world's scale (3D: its room for bodies) and the shaken box's pose and speed, `StressCube` its turn into the `Field` transform, as `DemoTweenComponent` does. What the scenes make (balls, sprites, cubes, the crowd, RmlUi nodes) is not written.
- **The count has one setter, `DemoGame::SetStressCount`,** shared by the panel's slider and the control API: it writes the `count` field of the scene's `StressStateComponent` (`SetCount`, only while the game is active) up to the cap and moves the state version when the count differs; an inspector write of the field moves none.
- **One row per scene, `DemoStressNames`:** `counted` is false for `StressCube` (one cube: no panel plate, no `count` in the state, no `set_count`); `needsRmlUi` marks `StressRmlUi`, which `IsOffered` lists (dropdown, `get_state.scenes`, `switch_scene`) only where `STRESS_WITH_RMLUI` is defined.
- **A renderer with no 3D** (headless) logs the engine's one error per 3D scene by design; a test gives it a `RecordingGpuDevice` (`GiveDevice()`).
- **The copies and their source:** BagiStress's `config/SceneConfig.xml` is the source of the scenes, and `tools/stress/assets/` of the copied files. `DemoStressDriftTest` compares them (but for what the demo adds); a scene added to BagiStress fails there until the copy follows.

## Control API

`DemoGameControl` (`AsControllable()`, owned by `DemoGame`): state `{"scene", "scenes"}`, one action `switch_scene` per offered scene that does not show; while a counted stress scene shows also the state `{"count", "maxCount"}` (the scene's cap) and the action `set_count`. Both go through `DemoGame::SwitchScene`, which moves the state version; `SceneManager::SetActiveScene` past it moves none.

## The components (`src/Demo/Components/`)

The contract of each is on its class.

- **The script of `Sprites/Gem`** (`assets/scripts/demo_gem.luau`, `src/Modules/LuauHost/CLAUDE.md`) hops it on `DemoBurst`. Nothing moves before the first Burst: the scene's pictures rely on it. `DemoGemHopComponent` is its C++ twin, in no shipped scene; `BagiDemoEquivalence.gem` (`tests/equivalence/`) holds the two equal.
- **`DemoTweenComponent`** writes the transform as a change of what it added before (the delta rule), so an editor drag or a typed value is kept and the node moves around it; with `Animate` off the node stands without the addition. **Limit:** the transform is the node's one position, so a Duplicate, or a save of a run in the Game mode, while a tween runs takes the pose of that moment.
- **`DemoOrbitComponent`** (circles a target, looks at it) and **`DemoSpinComponent`** (turns about +Y) write their node's pose from game time since their first update, so a pause holds it. They ignore `Animate` (no panel) and follow no delta rule. C++: a clip writes floats, a rotation is a quaternion.
- **`DemoControlsComponent`** is the game side of the emission slider (`UI/CLAUDE.md`: a widget owns no state): the slider's action sets the rate of the emitter named by `emitterNode`, from which `demoEmission` follows. It stays C++: the action's text is a number. A lower rate restarts that emitter's schedule, or it would stay silent (`Particles/CLAUDE.md`, "The simulation"). The rest of the panel needs no code: `config/DemoBindings.xml` answers the `Animate` toggle with a state machine that owns `demoAnimate`.
- **`DemoBoardComponent`**: the scripted model of the board scene, which also takes what a player asks for.
- **`DemoShapeComponent`** draws what the capsule, polygon and chain colliders of its node describe, and the rod of its distance joint, in a colour of its own.
- **`DemoPhysicsFieldComponent`** is the pointer target of the field and answers the button: it makes the balls from `nodes/DemoBall` and keeps their number under the cap.
- **`DemoPhysics3DFieldComponent`** is the same for the 3D field ("The 3D physics scene"); the scene's node files are `nodes/Demo*3D.xml`.
- **`DemoSceneSwitcherComponent`** fills the scene dropdown and publishes the shown scene's name for it.
- **`DemoStressPanelComponent`** is the game side of the count panel of the stress scenes ("The stress scenes").
- **`DemoTutorialComponent`** is the host of the tour `demoTour` (`config/DemoTutorial.xml`), the example of a game side of `src/Modules/BECore/Tutorial/`: a reflected view for the conditions, the event `DemoBurstEvent` it makes of the action `DemoBurst`, a situation that switches the tweens on and a rect it names around the fountain's spray.
- The names the XML shares with the code are in `DemoNames.h`.

## Content

- `config/`: `ApplicationConfig.xml` (the engine's file with `mode="Game"`), `GamesConfig.xml`, `SceneConfig.xml` and the node files of `nodes/` (content files: `tools/migrate/CLAUDE.md`), `TextureLibrary.xml`, `DemoBindings.xml` and `DemoBoardBindings.xml` (both registered for the cook in `DemoGame.cpp`), `DemoTutorial.xml` and `UIStrings.xml` (the words of the tour and of the panels, English and Russian).
- `assets/ui/`: the screens of `nodes/SceneSwitcher` and `nodes/StressPanel`; `stress_rmlui.rml` and `.rcss`: the panel of `StressRmlUi`, copies of BagiStress's, as `assets/models/crowd_figure.glb` is of `StressCrowd`'s.
- `assets/textures/demo_crate.png` and `demo_wall.png` (`assets/make_physics_models.py`): the crate's and the walls' base colour under a white tint; textures clamp, so each covers a face once. `demo_grade_lut.png`: the camera's table.
- `assets/textures/demo_atlas.png`: the engine's own drawing, cells of 64 pixels; the transparent pixels are white, so a sprite of it cannot show `Multiply` (a quad does).

## Tests

- `DemoTests` (`tests/`): `DemoSceneFixture.h` is the shipped scene (`--catalog` is added to its command line, so a case sees `DemoScene` unless it names another), sprite library and bindings (from the source folder: the test environment mounts no config of the demo) on a `RecordingRenderer` the size of the view, with clicks on the panel through `UIInput`; the configs are checked here, not in `BagiEngineTests` (it does not link the demo's classes). `DemoGuide*Test` pin what the guide pages say of their example scenes. A component that changes a reflected field while it runs fails `DemoSaveTest`. `DemoReflectionStateTest` holds the shipped scene to `Reflection/Diff/CLAUDE.md`: a replay repeats `ReflectedHash`, and each component comes back from its changed fields and from the patch against a default one.
- `DemoPhysicsTest` and `DemoPhysics3DTest` run the shipped physics scenes under fixed steps with `--physics` or `--physics3d` on the command line, giving the field a loader of the node files in the source folder; a refused body or shape is logged, so a clean log holds the content. The 3D one draws once through a `RecordingGpuDevice`, so the pointer picks.
- Both hold the scene to `tests/data/DemoPhysicsReference.txt` / `DemoPhysics3DReference.txt`, the bits of every body that can move after a portion and fixed steps. Lines are replaced by hand **only when the scene changed on purpose**; any other miss is a changed build or math until shown otherwise (`Physics/CLAUDE.md`, "Determinism").
- `BagiDemoScenario.physics` (`tests/scenarios/physics.jsonl`) pours by the panel's button and compares the picture a while later with `references/physics.png`: a changed scene retakes it, as `title.png` below.
- `DemoShowcaseTest` holds the showcase's models and its content (camera, one shadow, the sky's sun, files, the triangle budget, the 2D layer, the orbit); `DemoSceneQueries.h` is what the 3D scenes' tests share.
- `DemoSceneSwitchTest` (in `DemoTests`) holds every shipped scene to having the switcher and switches there and back with clicks. `DemoStressScenesTest` holds the stress scenes of the file (a row, a state, the switcher each), the panel's slider, `set_count`, the scene with no count, the by-design 3D error and what a left scene lets go of.
- `BagiDemoControlSmoke` (`tests/demo_smoke.py`) is the engine's generic control smoke (`tools/control/tests/smoke.py`) with the demo's own scenarios over its scenes, the physics methods and the gem's script; `DemoGameControlTest` holds the control API; `DemoStressDriftTest` holds the copies to their source. `BagiDemoCookVerify` cooks the demo's content.
- `BagiDemoAppSmoke` (`tests/demo_app_smoke.py`, macOS, label `extended`) makes the demo's macOS app from the build and runs it as another Mac would (`tools/export/CLAUDE.md`, "A game's app").
- `BagiDemoScenario.title` (`tests/scenarios/title.jsonl`) pins the title text written over `scene_set` and what the first frames draw: the screenshot is compared with `references/title.png` (macOS only; the tolerance fails a changed word, not anti-aliasing); `bagi_play.py <exe> <file> --update` retakes it. `BagiDemoGuideScript.<name>` run the guide's Python (`docs/guide/scripts/`).
