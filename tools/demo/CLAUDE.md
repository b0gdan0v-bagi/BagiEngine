# BagiDemo: the engine's demo scene

`BagiDemo` is an executable of the engine repository with an `IGame` of its own (`DemoGame`, name `Demo`, namespace `BECore::Demo`), no rules and no game state of its own. It starts on `DemoScene`, the engine's components, made to be browsed and changed in the editor, with `--board` on `BoardScene`, with `--physics` on `DemoPhysics` or with `--physics3d` on `DemoPhysics3D`; a dropdown in every scene switches between them, and so does the control API. It also shows the stress app's scenes ("The stress scenes"). It is **not a benchmark** (that is `BagiStress`, `tools/stress/CLAUDE.md`), so it is free to change what it shows. How a game plugs into the engine: `src/Modules/Games/CLAUDE.md`.

## Running it

```bash
cmake --build --preset macos-debug --target BagiDemo DemoTests
build/macos-debug/bin/BagiDemo            # Game mode (config/ApplicationConfig.xml)
build/macos-debug/bin/BagiDemo --editor   # the editor on the scene; Ctrl+Shift+E switches
build/macos-debug/bin/BagiDemo --tutorial # the tour of the scene starts at once
build/macos-debug/bin/BagiDemo --board    # the board scene
build/macos-debug/bin/BagiDemo --physics  # the physics scene
build/macos-debug/bin/BagiDemo --physics3d  # the 3D physics scene (a GPU window; headless draws no 3D)
```

The downloadable macOS app (pipeline `macos`, page `demo-macos`) is the editor with the demo's content, opening in the Chat layout with the agent connected: `python3 tools/export/export.py build --project . --target BagiDemo --config release --app --chat --zip-name BagiEngine-macos-arm64.zip` (`tools/export/CLAUDE.md`, "The macOS app"). The demo's game app (`--app --game`, "A game's app") is published nowhere.

The editor page in a browser: `python3 tools/web/build_and_deploy.py --game BagiDemo --preset web-editor`, then `python3 tools/web/serve.py --root build/web-editor-dist --host 127.0.0.1`. Its site pages are targets of `web/targets.json` (`tools/web/DEPLOY.md`, "Channels").

## The scene

A 1280 x 720 view. Each kind of thing sits under a group node (no components of its own), so the hierarchy reads as a list of features; the transforms under a group are scene positions, and `AddGlow` and `MultiplyGlass` are measured from the sprite they are nested under.

| Group | Nodes | Shows |
|-------|-------|-------|
| `Background` (layer -1) | `Sky`, `Stage`, `TweenStage` | quads on a lower layer |
| `Text` | `Title`, `Subtitle`, `WrappedText`, `*Caption` | outline, shadow, a second font family, a bold face, wrapping, Cyrillic; the captions name what stands above them |
| `Sprites` | `Gem`, `CrateStretched`, `ContainBox`, `Arrow`, `ArrowFlipped`, `AddBlend` / `AddGlow`, `MultiplyBlend` / `MultiplyGlass` | sprites by `spriteId`, the two fits, flip, the `Add` and `Multiply` blends |
| `Tweens` | `SlidingStar`, `TurningRing`, `BobbingArrow` | `DemoTweenComponent`: move and turn there and back |
| `Particles` | `Fountain`, `Sparks` | a looping emitter, and a one-shot one that fires at the start and again on the action `DemoBurst` |
| `Bindings` | the node itself | `BindingsComponent` with `DemoBindings`: the game side of the `Animate` toggle in data (`Bindings/CLAUDE.md`) |
| `Panel` (layer 10) | the node itself | a `SceneView` canvas (it scales with the editor's viewport): the text field `NameField` (nothing answers it; near the top so a phone's keyboard leaves it in sight), `Burst`, the `Animate` toggle, the `Emission` slider and its label; beside it `DemoControlsComponent` |
| `Tutorial` (layer 100) | the node itself | the screen of the tour (`Tutorial/CLAUDE.md`, "The screen"), empty until the tour runs |
| `SceneSwitcher` (layer 20) | the node itself | the scene dropdown ("The scene switcher") |

Moving a node does not move its caption.

## The board scene

The example of `src/Modules/BECore/Board/`: a board assembled in data that stands in for a tile game and a chess game. Zones are nodes below `Board` (a stack, rows, two grids of discards, a grid of squares, a ring), the item node files are in `config/nodes/`. `DemoBoardComponent` is the model and holds no position; the panel's two buttons step its script and start it over. `config/DemoBoardBindings.xml` (the node `BoardBindings`) is all that joins it to the board: it shows the view and brings the gestures of the board's `ItemGesturesComponent` back (lift, select, discard, move, capture). The bindings start at a scene update, so until a Play the editor shows the preview that the zones ask for (`previewCount`), not the model.

## The physics scene

2D physics (`src/Modules/Physics/CLAUDE.md`) as content, with no debug draw: the node `PhysicsField` is a field closed by the static boxes of `Walls`; `Obstacles` holds slanted planks (boxes), round pegs (spheres under a sprite), a capsule, a polygon (`Rock`) and a chain (`Bowl`); `Windmill` is a kinematic body that turns, its second blade a collider on a child node; `Pendulum` is a bob on a distance joint and `HangingChain` links on revolute joints, both started off the vertical and pushed by the balls. The engine renders no capsule, polygon, chain or joint, so those three nodes and the bob carry `DemoShapeComponent`. The panel at the right has the button `PhysicsPortion` and a word about the click.

A left press on the field pours a portion of balls there, the button one near the top; they drop one at a time on the fixed steps, and past the cap the oldest goes. A ball starts at **whole units** of the field (the press is floored, a portion spreads by a table of whole offsets, no random numbers): the demo is compiled with floating-point contraction, so a computed place could differ by a bit between platforms and the simulation with it (`Physics/CLAUDE.md`, "Determinism").

## The 3D physics scene

`DemoPhysics3D` (3D physics as content, `Physics/Jolt/CLAUDE.md`; a field of 12 by 12 m): a static **mesh** terrain (`assets/models/demo_terrain.glb`: low hills and a ramp up to a shelf at the back, collided as the same model it draws), four wall boxes, a camera above with a shadow, and the node `PhysicsField3D`, the pointer target, holding them and the poured objects. `DemoPhysics3DFieldComponent` pours balls, crates, capsules and crystals (`nodes/DemoBall3D`, `DemoCrate3D`, `DemoPill3D`, `DemoCrystal3D`, the last a **hull** of `demo_crystal.glb`).

- **The click** is the camera's ray through the pointer cut with the plane `y = groundHeight` (the terrain's height, not the starting one) and **floored to whole metres**, the objects starting at `spawnHeight` over it. The button pours at the ramp; the kinds cycle by tables of whole numbers.
- **The engine draws no sphere or capsule**, so a ball and a capsule are rounded boxes of the collider's reach. The two models are written by `assets/make_physics_models.py`. No scenario has a picture of it: a headless run draws no 3D.
- **`Puppet`**, a jointed figure roped to a gallows, is inline: joint paths start at the scene root.

## The scene switcher

Every scene of `config/SceneConfig.xml`, a new one too, ends with `<node ref="nodes/SceneSwitcher" />`, or there is no way out of it. The dropdown is in the screen document `assets/ui/demo_scene_switcher.ui.xml` and not in `elements` of the node file: its options are made while it runs, and inline elements are saved, so a Save would write them and turn the reference into an inline node. A choice is an action that `DemoGame` answers, so it works only while the game is active.

## The stress scenes

`StressSprites`, `StressEntities`, `StressUi`, `StressPhysics`, `StressPhysics3D`, `StressCube`, `StressCubes`, `StressCrowd` and `StressRmlUi` are copies of the scenes of the same names in `tools/stress/config/SceneConfig.xml`, with a node `StressState` (a `StressStateComponent`), the panel and the switcher added; `StressRunComponent` stays on its `Run` node and, with the default settings, measures nothing. `StressEntities` also sets `markers` and `StressPhysics3D` `meshes`, so they draw here (BagiStress draws nothing of them). The module is linked in (`StressModule`), so `StressGame` is registered here too and never started: `config/GamesConfig.xml` names `Demo` the default.

- **The state is the scene's own:** the `StressStateComponent` makes the context that `FindStressContext` finds for the stress components (`tools/stress/CLAUDE.md`, "The arguments and the state"), so `StressGame::GetActive()` is null and nothing reads the stress flags or a page's `?stress-*` query. Its `count` is the number of objects the scene starts with, small so a Debug frame stays fast; `DemoStressNames` (`DemoNames.h`) holds that number and the cap of each scene, and `DemoStressScenesTest` holds the file to it.
- **A scene that is left lets go of what runs outside it:** `DemoGame::SwitchScene` calls `Stress::ReleaseStressScene` for the scene it leaves, which cancels the tweens of `StressEntities`, removes its nodes and the RmlUi documents of `StressRmlUi` (contexts of a global runtime); the next update builds them again. The sprites, the labels and the physics world run only in the active scene (the test holds it). A switch past `DemoGame::SwitchScene` (`SceneManager::SetActiveScene`) lets go of nothing.
- **`StressUi` sets the language of the string table** to the state's `language` (English) when it runs, as in BagiStress; its labels' words are the `stress.label.*` keys of the demo's `UIStrings.xml` (a copy of the stress app's).
- **Limits of a Save of a run** (the editor refuses a Save during Play): `StressPhysics` and `StressPhysics3D` write the world's scale (3D: its room for bodies) and the pose and speed of the shaken box into their fields as it runs, and `StressCube` writes its turn into the transform of the `Field` node, as `DemoTweenComponent` does with a pose. The balls, sprites, labels, cubes, the crowd's characters, the RmlUi `Docs` and `Panel` nodes and the nodes the fields make are never written.
- **The count has one setter, `DemoGame::SetStressCount`,** shared by the panel's slider and the control API: it writes the `count` field of the scene's `StressStateComponent` (`StressStateComponent::SetCount`: the field and the state agree, and the field is written only while the game is active, as `Games/CLAUDE.md` asks) up to the scene's cap, and moves the state version when the count differs. A write of the field in the inspector reaches the state too but does not move it.
- **The panel** is the node `StressPanel` (`nodes/StressPanel.xml`, the screen `assets/ui/demo_stress_panel.ui.xml`, layer 10, right of the dropdown): a label and a slider. `DemoStressPanelComponent` publishes `demoStressCount` and sets the slider's range to `1..` the cap of the shown scene, so one document serves every counted scene; the slider's action `DemoStressCount` is answered by `DemoGame`, like the dropdown's.
- **One row per scene, `DemoStressNames`:** `counted` is false for `StressCube` (one cube: no panel plate, no `count` in the state, no `set_count`, `GetStressCount()` answers none); `needsRmlUi` marks `StressRmlUi`. The file has `StressRmlUi` in every build, but `DemoStressNames::IsOffered` lists it (dropdown, `get_state.scenes`, `switch_scene`) only where `STRESS_WITH_RMLUI` is defined, i.e. a build with the RmlUi host; the web presets build none, so the page has eight stress scenes.
- **The 3D scenes on a renderer with no 3D** (the software one, headless runs, the tests' `RecordingRenderer` with no GPU device) log the engine's one error per scene ("cannot draw in 3D") by design; a test that wants them built gives the renderer a `RecordingGpuDevice` (`GiveDevice()`).
- **The copies and their source:** BagiStress's `config/SceneConfig.xml` is the source of the scenes, and `tools/stress/assets/` of the copied files (`models/crowd_figure.glb`, `physics_gem.glb`, `physics_floor.glb`, `ui/stress_rmlui.rml`, `ui/stress_rmlui.rcss`). `DemoStressDriftTest` compares them (the scenes subtree by subtree, but for the node `StressState`, the two references and `markers="true"` on the `StressEntitiesComponent` and `meshes="true"` on the `StressPhysics3DComponent` the demo adds, so the 3D scene draws; the assets byte for byte) and says which node differs; a scene or a node added to BagiStress fails there until the demo's copy follows.

## Control API

`DemoGameControl` (`AsControllable()`, owned by `DemoGame`): state `{"scene", "scenes"}`, one action `switch_scene` per offered scene that does not show; while a counted stress scene shows also the state `{"count", "maxCount"}` (the scene's cap) and the action `set_count`. The dropdown and the API go through `DemoGame::SwitchScene`, so either moves the state version; a call of `SceneManager::SetActiveScene` past it moves none.

## The components (`src/Demo/Components/`)

The contract of each is on its class.

- **The script of `Sprites/Gem`** (`assets/scripts/demo_gem.luau`, `src/Modules/LuauHost/CLAUDE.md`) hops it on `DemoBurst`. Nothing moves before the first Burst: the scene's pictures rely on it. `DemoGemHopComponent` is its C++ twin, in no shipped scene; `BagiDemoEquivalence.gem` (`tests/equivalence/`) holds the two equal.
- **`DemoTweenComponent`** writes the transform as a change of what it added before (the delta rule), so an editor drag or a typed value is kept and the node moves around it; with `Animate` off the node stands without the addition. **Limit:** the transform is the node's one position, so a Duplicate, or a save of a run in the Game mode, while a tween runs takes the pose of that moment.
- **`DemoControlsComponent`** is the game side of the emission slider (`UI/CLAUDE.md`: a widget owns no state): the slider's action sets the rate of the emitter named by `emitterNode`, from which `demoEmission` follows. It stays C++ because the action's text is a number, which no formula makes of it. A lower rate restarts that emitter's schedule, or it would stay silent (`Particles/CLAUDE.md`, "The simulation"). The rest of the panel needs no code: `Burst`'s action is `Sparks`' `burstAction`, and `config/DemoBindings.xml` answers the `Animate` toggle with a state machine that writes `demoAnimate`, which it owns: whoever wants the tweens on or off sends the toggle's action. It starts at the first scene update.
- **`DemoBoardComponent`**: the scripted model of the board scene, which also takes what a player asks for.
- **`DemoShapeComponent`** draws what the capsule, polygon and chain colliders of its node describe, and the rod of its distance joint, in a colour of its own.
- **`DemoPhysicsFieldComponent`** is the pointer target of the field and answers the button: it makes the balls from `nodes/DemoBall` and keeps their number under the cap.
- **`DemoPhysics3DFieldComponent`** is the same for the 3D field ("The 3D physics scene"); the scene's node files are `nodes/Demo*3D.xml`.
- **`DemoSceneSwitcherComponent`** fills the scene dropdown and publishes the shown scene's name for it.
- **`DemoStressPanelComponent`** is the game side of the count panel of the stress scenes ("The stress scenes").
- **`DemoTutorialComponent`** is the host of the tour `demoTour` (`config/DemoTutorial.xml`), the example of a game side of `src/Modules/BECore/Tutorial/`: a reflected view for the conditions, the event `DemoBurstEvent` it makes of the action `DemoBurst`, a situation that switches the tweens on and a rect it names around the fountain's spray (a node of no size is no target). `--tutorial` or the control method `tutorial_start` starts the tour; the panel has no button for it. The progress is saved nowhere. It registers the file for the cook.
- The names the XML shares with the code are in `DemoNames.h`.

## Content

- `config/`: `ApplicationConfig.xml` (the engine's file with `mode="Game"`), `GamesConfig.xml`, `SceneConfig.xml` and the node files of `nodes/` (content files: `tools/migrate/CLAUDE.md`), `TextureLibrary.xml`, `DemoBindings.xml` and `DemoBoardBindings.xml` (both registered for the cook in `DemoGame.cpp`), `DemoTutorial.xml` and `UIStrings.xml` (the words of the tour and of the panels, English and Russian). `nodes/DemoBall` is a ball of the physics scene, named only by the code (`DemoNames.h`).
- `assets/ui/demo_scene_switcher.ui.xml`: the screen of `nodes/SceneSwitcher`; `demo_stress_panel.ui.xml`: the screen of `nodes/StressPanel`; `stress_rmlui.rml` and `.rcss`: the panel of `StressRmlUi`, copies of BagiStress's. `assets/models/crowd_figure.glb`: the model of `StressCrowd`, a copy.
- `assets/textures/demo_atlas.png`: the engine's own drawing, cells of 64 pixels; the transparent pixels are white, so a sprite of it cannot show `Multiply` (a quad does).

## Tests

- `DemoTests` (`tests/`): `DemoSceneFixture.h` is the shipped scene, sprite library and bindings (from the source folder: the test environment mounts no config of the demo) on a `RecordingRenderer` the size of the view, with clicks on the panel through `UIInput`; the configs are checked here and not in `BagiEngineTests`, which does not link the demo's classes. The `DemoGuide*Test` cases pin what the guide pages say of their example scenes (`docs/guide/examples/`). `DemoTutorialComponent::Use` gives a test the library and the strings from the source folder. A component that changes a reflected field while it runs, or at attach, fails `DemoSaveTest`. `DemoReflectionStateTest` holds the shipped scene to `Reflection/Diff/CLAUDE.md`: a replay repeats `ReflectedHash`, and each component comes back from its changed fields and from the patch against a default one.
- `DemoPhysicsTest` and `DemoPhysics3DTest` run the shipped physics scenes under fixed steps with `--physics` or `--physics3d` on the command line, giving the field a loader of the node files in the source folder; a refused body or shape is logged, so a clean log holds the content. The 3D one's renderer has a `RecordingGpuDevice`, so the scene draws once and the pointer picks.
- Both hold the scene to `tests/data/DemoPhysicsReference.txt` / `DemoPhysics3DReference.txt`, the bits of every body that can move after one portion and a run of fixed steps. The lines are replaced by hand, from those the failing case prints, **only when the scene changed on purpose** (`config/SceneConfig.xml`, the ball's node file, how the field pours); any other miss is a changed build or math until shown otherwise (`Physics/CLAUDE.md`, "Determinism").
- `BagiDemoScenario.physics` (`tests/scenarios/physics.jsonl`) pours by the panel's button and compares the picture a while later with `references/physics.png`, with the tolerance of the title's: a changed scene retakes it, as `title.png` below.
- `DemoSceneSwitchTest` (in `DemoTests`) holds every shipped scene to having the switcher and switches there and back with clicks. `DemoStressScenesTest` holds the stress scenes of the file (a row, a state, the switcher each), their field of the small count after either way of switching, the panel's slider and the control API's `set_count`, the scene with no count, the by-design 3D error and what a scene that is left lets go of; `DemoSaveTest` and `DemoReflectionStateTest` also hold them to their rules.
- `BagiDemoControlSmoke` (`tests/demo_smoke.py`) is the engine's generic control smoke (`tools/control/tests/smoke.py`) with the demo's own scenarios over its scenes, the physics methods and the gem's script; `DemoGameControlTest` holds the control API; `DemoStressDriftTest` holds the copies to their source. `BagiDemoCookVerify` cooks the demo's content.
- `BagiDemoAppSmoke` (`tests/demo_app_smoke.py`, macOS, label `extended`) makes the demo's macOS app from the build, cooked, and runs it as another Mac would (`tools/export/CLAUDE.md`, "A game's app"). It needs a window session and `slangc`; `--app <bundle>` runs it on an app that exists.
- `BagiDemoScenario.title` (`tests/scenarios/title.jsonl`) pins the title text written over `scene_set` and what the first frames draw: the screenshot is compared with `references/title.png` with a tolerance chosen to absorb another machine's anti-aliasing (taken and checked on macOS only) and to fail a changed word; `bagi_play.py <exe> <file> --update` retakes it. `BagiDemoGuideScript.<name>` run the Python of the guide (`docs/guide/scripts/`).
