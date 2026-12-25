# A tutorial

You will play the tour the demo ships, read the file that describes it, see what an app adds around that file (a node on a scene, two words in its strings, a class in C++), keep what the player has done, and play the whole tour from a Python script. Every block below is an excerpt of a real file: the demo's own content and source, the engine's screen, or the script of this page.

You need the build from [Run the demo](run-the-demo.md). It helps to have read [Input actions](input-actions.md) and [A save](save-game.md).

## What a tutorial is

A tutorial is a list of **steps** in a data file. A step says when it is done, what it says, what it points at and what the player may press meanwhile. The engine runs the steps and shows them. The app answers questions about itself. So the engine knows nothing of your rules, and most of a tutorial changes without a build.

## Play the demo's tour

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --tutorial
```

![The demo scene darkened, the Burst button framed with an arrow under it, and a plate that says Press Burst to fire a burst of stars, with a Skip the tour button](img/tutorial-step.png)

(The picture is taken with `python3 tools/docs/guide_shots.py --only tutorial-step`.) Read the first text and press **Next**. The picture is the second step. Try the slider or **Animate**: nothing happens, because this step takes only the thing it points at. Press **Burst** and the tour goes on. **Skip the tour** leaves it at any step. `--tutorial` is a switch of the demo, not of every app; it opens the catalog scene, the one the tour is about, like `--catalog` does.

## The document

The tour is `tools/demo/config/DemoTutorial.xml`:

<!-- source: tools/demo/config/DemoTutorial.xml -->
```xml
<Tutorials>
  <context view="DemoTutorialView"/>
  <tutorials>
    <tutorial id="demoTour">
      <steps>
        <step id="welcome" confirm="true" dim="true" text="demo.tour.welcome"/>
        <step id="burst" doneEvent="DemoBurstEvent" input="Target" dim="true" text="demo.tour.burst">
          <target canvas="Panel" element="Burst"/>
        </step>
```

`context` names the objects the conditions of the file may read: here one, called `view`, of the C++ type `DemoTutorialView`. Every step needs a way to be done, and has an `id` of its own:

- `confirm="true"`: the player presses Next.
- `doneEvent`: the app says that something happened. `DemoBurstEvent` is an event of the demo.
- `done`: a condition holds.

`target` is what the step points at. `dim="true"` darkens the rest of the screen, and `input="Target"` lets the player press the target and nothing else of the app (Skip, and Next where there is one, still work), so a step cannot be passed by accident. The other steps show the other kinds of target:

<!-- source: tools/demo/config/DemoTutorial.xml -->
```xml
<step id="gem" confirm="true" dim="true" text="demo.tour.gem">
  <target node="Sprites/Gem"/>
</step>
<step id="fountain" confirm="true" dim="true" text="demo.tour.fountain">
  <target rect="fountain"/>
  <args>
    <arg name="rate"><number from="view.emission"/></arg>
  </args>
</step>
<step id="animate" input="Target" dim="true" text="demo.tour.animate">
  <done expr="!view.animate"/>
  <situation name="tweensOn"/>
  <target canvas="Panel" element="Animate"/>
</step>
```

- `canvas` with `element` is an element of a UI screen: the node that has the screen, and the element's name.
- `node` is a node of the scene, by its path.
- `rect` is a name that only the app understands, for a thing that is no single node: here the spray above the fountain.
- `args` puts a value into the text.
- `done` reads the view: the step ends when the tweens have stopped.
- `situation` asks the app to make the scene ready. This step asks the player to stop the tweens, so they have to run when it begins.

The steps run in the order they are written. A step can also wait before it starts (`when`, `startEvent`) and choose what follows (`next`, `branches`). The whole grammar is in `src/Modules/BECore/Tutorial/CLAUDE.md`. A file with a mistake in it, a misspelt key too, is refused as a whole, and the log has a line for what is wrong.

## Put the screen on the scene

One node shows every tutorial of a scene:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<node name="Tutorial" layer="100">
  <components>
    <component type="TutorialOverlayComponent" />
    <component type="UICanvasComponent" source="assets/ui/tutorial.ui.xml" space="Screen" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" visible="false" />
    <component type="DemoTutorialComponent" fountainNode="Particles/Fountain" />
  </components>
</node>
```

- The **layer** is above everything else, so the node lies over what it darkens.
- `TutorialOverlayComponent` runs the tutorial and draws the dim, the frame and the arrow. It comes **before** the canvas, so the text lies over the dim.
- The canvas shows the plate with the text, Next and Skip. Write `visible="false"`: the overlay shows it when a step is on screen. With no tutorial running, nothing is drawn.
- The third component is the demo's own C++, below.

The screen `assets/ui/tutorial.ui.xml` ships with the engine. To change its look, put a file of the same name into your app's `assets/ui/`, and keep the region and the element names.

## Give it words

The engine ships no strings. An app adds the two words of the buttons, `tutorial.next` and `tutorial.skip`, and the texts of its steps to the `UIStrings.xml` of its `config` folder. The demo's is `tools/demo/config/UIStrings.xml`:

<!-- source: tools/demo/config/UIStrings.xml -->
```xml
<language id="en">
    <string key="tutorial.next" text="Next"/>
    <string key="tutorial.skip" text="Skip the tour"/>
...
    <string key="demo.tour.fountain" text="This fountain is a looping emitter: {rate} particles a second."/>
```

`{rate}` is where the value of the argument `rate` goes. Another language is another `language` block with the same keys.

## The app side in C++

The app gives the tutorial a **host**: a class that implements `ITutorialHost` (`src/Modules/BECore/Tutorial/TutorialHost.h`). In the demo it is `DemoTutorialComponent`. First, what the conditions read is a reflected class, and what a step waits for is an event:

<!-- source: tools/demo/src/Demo/Components/DemoTutorialComponent.h -->
```cpp
struct DemoTutorialView {
    BE_CLASS(DemoTutorialView)

    /// The tweens run
    BE_REFLECT_FIELD bool animate = true;
    /// The particles a second of the looping emitter
    BE_REFLECT_FIELD float emission = 0.0f;
};
...
struct DemoBurstEvent : EventBase<DemoBurstEvent> {
    BE_EVENT(DemoBurstEvent)
};
```

The host fills the view when it is asked, makes the situation, and says where its `rect` is, in units of the scene:

<!-- source: tools/demo/src/Demo/Components/DemoTutorialComponent.cpp -->
```cpp
bool DemoTutorialComponent::PrepareTutorialSituation(PoolString name, StringView /*argument*/) {
    if (!HasTutorialSituation(name)) {
        return false;
    }
    // Asked for as the toggle asks: the variable has an owner (config/DemoBindings.xml), and a write behind its back would leave its state wrong
    InputEvents::ActionEvent::Emit(DemoNames::animateAction, PoolString::Intern(DemoNames::on));
    return true;
}

Optional<Rect> DemoTutorialComponent::GetTutorialRect(PoolString name) {
    if (name != DemoNames::fountainRect) {
        return {};
    }
...
    // The emitter stands at the centre of its node's rect and throws upwards
    const Rect& rect = box->GetUprightRect();
    const float x = rect.x + rect.w * 0.5f;
    const float y = rect.y + rect.h * 0.5f;
    return Rect{x - _sprayWidth * 0.5f, y - _sprayHeight, _sprayWidth, _sprayHeight};
}
...
void DemoTutorialComponent::OnAction(const InputEvents::ActionEvent& event) {
    if (event.action == DemoNames::burstAction) {
        DemoBurstEvent::Emit();
    }
}
```

The last function turns the press of **Burst** into the event the second step waits for. A step waits for a kind of event and cannot look inside it, so "this button was pressed" is an event of its own.

Then the **runner**, the object that runs one tutorial at a time. The file is read with `LoadTutorialLibrary("DemoTutorial")`, and the rest is:

<!-- source: tools/demo/src/Demo/Components/DemoTutorialComponent.cpp -->
```cpp
_library = MakeUnique<TutorialLibrary>(std::move(library));
_context.emplace(_library->context);
if (const auto level = _library->context.IndexOf(DemoNames::viewLevel)) {
    _context->Set(*level, _view);
}
_runner = MakeUnique<TutorialRunner>(*_library, *this, _progress, CoreManager::GetUIStrings());
_runner->AttachTo(CoreManager::GetTutorials());
...
if (const auto started = _runner->Start(DemoNames::tour); !started.has_value()) {
    LOG_WARNING("DemoTutorialComponent: the tour does not start: {}", started.error().message);
}
```

The library stays where it is: the context points into it. `AttachTo` offers the runner to the overlay and to tools. The overlay updates it every frame, so the app does not. `Start` is refused for a tutorial the player has finished, so an app can call it at every launch. The refusal (`tutorial_finished` over the control API) is the expected answer then, not worth a warning.

One more line lets a release build read the file in its binary form (see [Where the data lives](where-the-data-lives.md)):

<!-- source: tools/demo/src/Demo/Components/DemoTutorialComponent.cpp -->
```cpp
const CookableConfig<TutorialLibrary> kTutorialCooker{DemoNames::tutorialConfig, true};
```

## Keep the progress, skip and replay

The runner writes what the player has done into a `TutorialProgress`: which tutorials are finished or skipped, where an unfinished one stopped and which steps were shown. The demo keeps it in memory only. In your app, make it a field of the state of your save, marked `BE_REFLECT_FIELD` like the others ([A save](save-game.md)), and save when its `GetVersion()` has moved. Load the save while no tutorial runs. After that an unfinished tutorial goes on where it stopped, and a step that was shown is passed over, unless it says `repeat="true"`.

Skipping needs no code. The button of the plate sends an action:

<!-- source: assets/ui/tutorial.ui.xml -->
```xml
<component type="UIInputClicker" action="TutorialSkip"/>
```

The overlay listens for four of them: `TutorialNext`, `TutorialSkip`, `TutorialStart` and `TutorialReplay`. For the last two, the `value` is the id of a tutorial. So a "show the tutorial again" button on an options screen of the same scene is a clicker with the action `TutorialReplay` and the value `demoTour`.

## Play it from a script

A tool drives a tutorial with four calls of the control API ([The control API from Python](control-api.md)): `tutorial_state`, `tutorial_start`, `tutorial_advance` and `tutorial_skip`. The state names the step, its text, what input it takes and where its target is on the screen, in pixels. That is enough to play the tour as a player would:

<!-- source: docs/guide/scripts/run_the_tutorial.py -->
```python
def follow(session: AppSession, state: dict) -> None:
    """Does what the active step asks of a player."""
    step = state["step"]
    if state["input"] == "target":
        press = session.call("ui_click", {"name": OUTSIDE_TARGET[step]})
        print("  a press on", OUTSIDE_TARGET[step], "is taken by:", press["takenBy"])
        assert press["takenBy"] == "target"
        assert settle(session)["step"] == step
        target = state["target"]
        session.call("click_at", {"x": target["x"] + target["w"] / 2, "y": target["y"] + target["h"] / 2})
    elif step == ADVANCED_STEP:
        session.call("tutorial_advance")
    else:
        assert state["confirm"]
        session.call("ui_click", {"name": NEXT_BUTTON})
```

A press outside the target is taken before it reaches the button (`takenBy` is `target`: something above the element took it), and the step stays. A press in the middle of the target does what a player's would. The app moves only on `step`, and `settle` steps two frames: one ends the step, the next shows the one that follows:

<!-- source: docs/guide/scripts/run_the_tutorial.py -->
```python
def settle(session: AppSession) -> dict:
    session.step(SETTLE_FRAMES, FRAME_SECONDS)
    return session.call("tutorial_state")
```

<!-- source: docs/guide/scripts/run_the_tutorial.py -->
```python
session.call("tutorial_start", {"id": TOUR, "replay": True})
state = settle(session)
seen = []
while state["phase"] == "active":
    seen.append(state["step"])
    assert len(seen) <= len(STEPS), f"the tour does not end: {seen}"
    print(f"step {state['step']}: {state['text']}")
    follow(session, state)
    state = settle(session)
assert seen == STEPS, seen
assert (state["phase"], record_state(state)) == ("idle", "completed"), state
```

`tutorial_advance` ends a step as if it were done, but **does nothing the step asks of the player**: the app stays as it was. Use it to get past a step a script cannot play. Run the script from the root of the repository:

<!-- command -->
```bash
python3 docs/guide/scripts/run_the_tutorial.py
```

It printed, as run on the machine of the writer:

<!-- illustration: the output of run_the_tutorial.py on the machine of the writer -->
```text
step welcome: This is the demo scene. A short tour shows what it can do.
step burst: Press Burst to fire a burst of stars.
  a press on Animate is taken by: target
step gem: This gem is a sprite. In the editor, pick it and change a field.
step fountain: This fountain is a looping emitter: 40 particles a second.
step animate: The tweens are running. Press Animate to stop them.
  a press on Burst is taken by: target
step bye: The tweens run again. That was the tour.
the tour is completed
refused: tutorial_finished
after a skip the tour is skipped
log problems: []
```

The last lines are the rest of the script: a finished tutorial starts again only with `replay`, and a skip ends it as skipped.

## What you did

You played a tour, read the steps behind it and the three kinds of target, put the screen on a scene with one node, gave it its words, read the host that answers for the app, saw where the progress goes and what skips and replays a tutorial, and drove the whole tour from Python.
