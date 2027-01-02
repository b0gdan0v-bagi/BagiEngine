# Tutorial: guided steps described in data

An app's tutorial is a document: tutorials of steps, each with conditions over objects of the app (`Values/CLAUDE.md`), events by name and the situation it asks the app for. Nothing here knows an app; the runner draws nothing, and one component shows its step ("The screen").

## The document

`TutorialData.h` holds the reflected types, so XML and binary (and the other formats of the reflection) come from them.

```xml
<Tutorials>
  <context view="TableView"/>
  <tutorials>
    <tutorial id="firstHand">
      <steps>
        <step id="draw" confirm="true" text="tutorial.draw"/>
        <step id="pung" doneEvent="SetClaimed" text="tutorial.pung">
          <when expr="view.canPung"/>
          <done expr="view.melds > 0"/>
          <branches><branch to="end"><when expr="view.melds > 3"/></branch></branches>
        </step>
      </steps>
    </tutorial>
  </tutorials>
</Tutorials>
```

- `context` and the optional `formulas` come first: a condition is linked against what was read before it (`Values/CLAUDE.md`, "The `<context>` element").
- `when` (true when not written), `done` (optional) and the `when` of a branch are `Value<bool>`: a literal, `from` or `expr`.
- A step needs a way to be done: `done`, `doneEvent` or `confirm="true"`. `done` is an `Optional`, so `done="false"` is written and never ends the step, unlike no `done`.
- `startEvent` and `doneEvent` name events that can be subscribed by name (`Events/CLAUDE.md`, "By name"). Beside a `doneEvent`, `done` ends nothing by itself: it is the condition under which the event ends the step, since a condition cannot read the fields of an event.
- `<situation name="deal" argument="pungHand"/>` in a step asks the app for a fixed situation ("Situations"). The argument is free text for the app; one without a name is refused.
- `text` is the key of the step's text and `<args>` the values it shows ("Text").
- `target`, `input` and `dim` say what the step points at and what it asks of the screen ("Targets"). `plate="Above"` (`Below`, the default, `Right`, `Left`) is the side of the target the plate tries first, and `keepClear` names what it must not cover: both for a step whose text speaks of something the default would cover.
- `next` and a branch's `to` name a step of the same tutorial or `end`, which no step may take as its id. An empty `next` is the step that follows.

## Targets

```xml
<step id="burst" confirm="true" input="Target" dim="true">
  <target canvas="Panel" element="ControlsPlate/Burst"/>   <!-- or: node="Sprites/Gem"  or: rect="fountain" -->
</step>
```

- `target` names one thing, or is not written. `canvas` and `element`, always together: the scene node path (`Scene/SceneNodePath.h`) of the node with a canvas, and an element name, or names joined by `/` where each next one is looked for below the one found. `node`: the scene node path of a world object. `rect`: a name the app answers (`ITutorialHost::GetTutorialRect`), in scene units of the scene the tutorial is shown in; an empty answer means the thing is not on screen now.
- `input` is `All` (when not written) or `Target`, the target only, which needs a target.
- `dim="true"` darkens the screen around the target, all of it in a step that points at nothing.
- `<keepClear/>` names a second thing, with the same three kinds, the same refusals and the same resolving as `target`; empty, or not on screen, is none. The plate moves only when it would cover it: past it on a side of the target, the arrow crossing it, or, with no target on screen, to another edge. Where nothing clears it, it is ignored. It is no part of the target: it is dimmed like the rest, `input="Target"` blocks it, and `tutorial_state` does not report it (`TutorialOverlayLayout`).
- The runner reads none of these four: they are for what shows the step.

**Resolving** (`FindTutorialTargetRect`, `TutorialTarget.h`) gives a rect in render output pixels of the pass that drew the scene last, not clipped to the output: an element through the transform of its canvas, a node (the rect around the corners of its box) and an app rect through the view fit of the scene. The target is missing, an empty answer, when the step writes none; when no node is at the path, or it or an ancestor is hidden in the editor or not visible (`SetVisible`); for an element, when the node has no enabled and visible canvas with a layout, the canvas no element of that path, or the element an empty rect (hidden, a closed popup); for a world node, without a box of a positive size (`Scene/NodeBox.h`); for an app rect, when the host answers nothing; and for any rect with no area. A caller that asks every frame keeps the scratch buffer it passes; nothing is interned.

## Loading

`ReadTutorialLibrary` takes any deserializer, `LoadTutorialLibrary` a config by name. **Any error refuses the whole document**: a field that failed to load keeps its default, and the default of `when` is true, so a half-read tutorial would run past the condition it lost. For the same reason the read is strict about booleans and numbers, and a finding of the load diagnostics (an unknown key, a misspelt `<when>` among them) is an error here, with or without `--strict-config`; a cooked file has none, the cook refuses them. After a clean read every problem of the checks above is reported, one message each, naming the tutorial and the step.

An app has its file cooked by registering it beside its host, `CookableConfig<TutorialLibrary> registrar{"Stem", true};` (`Cook/CLAUDE.md`, "Registering a config"; `true` reads numbers and booleans as strictly as the loader). The cook itself runs none of the checks: they run when the app loads the `.bin`. The example of a whole app side is `DemoTutorialComponent` (`tools/demo/CLAUDE.md`).

## The runner

`TutorialRunner` runs one tutorial of a library at a time. The app implements `ITutorialHost` and calls `Update` once a frame, unless the overlay does it ("The screen"); the runner draws nothing and takes no input.

- **Borrowed:** the library, the host, the progress and the string table outlive the runner. The host builds its `Context` over the library's `context` field, so the library is not moved after that.
- **Phases:** `Idle`; `Waiting` until the step's `when` holds (and its `startEvent` came); `Active` until the step is done. `Update` makes at most one change of phase, so every phase is seen for a frame, and a steady one allocates nothing. `GetVersion` grows with every change of phase, step or tutorial.
- **A condition holds only when it can be read:** with no context, or no object at a level the value reads, it is false. A literal needs no context. The host's context getter only answers and never calls the runner back.
- **Done:** `done` ends an active step once it holds, a `doneEvent` when it comes ("Events"); `Confirm` ends an active step with `confirm`; a step with `confirm` alone waits for it.
- **Next:** at the end of a step the first branch whose `when` holds names the step that follows, else `next`, else the step written after it. `end`, or past the last step, completes the tutorial. A branch may go back.
- **Leaving:** `Skip` is the player's choice and ends the tutorial as skipped; `Stop` leaves it unfinished (a scene change). `Advance` is for tools and QA: it ends the current step, waiting or active, as if it were done, end rule included.
- **Starting:** `Start` is refused for a finished tutorial (completed or skipped); `Replay` forgets what is known and starts. A `Replay` refused before a run begins forgets nothing.

## Text

`GetText` is the active step's `text` key in the current language of the `UIStrings` the runner borrows (a missing key shows as the key), its `{name}` filled as a tooltip fills them (`Values/Explain/CLAUDE.md`, "The tooltip"). It is empty when no step is active or the step has no key. Braces are the tooltip's business only: a screen that expands variables in what it shows escapes them first.

```xml
<step id="more" confirm="true" text="tutorial.need">
  <args>
    <arg name="n" explain="true"><integer expr="10 + 2 * view.level"/></arg>
    <arg name="suit" key="true"><word from="view.suit"/></arg>
  </args>
</step>
```

- An argument has a name, unique in the step, and exactly one value: `integer`, `number` (float) or `word`, each a value over the context.
- A number shows its value alone; with `explain` the parts of its formula follow, in the words of the string table. A word is its text without quotes; with `key` it is looked up in the table. A value the context cannot give is `?`.
- **When it changes:** the text is made at activation and looked at again by each `Update` of an active step. It is made anew only when the strings or an evaluated value moved, or, for an explained argument, the version key of the levels it reads: the parts can differ under an unchanged value. A level with no version counter has no key, so such an explanation follows its value alone. A host that calls `Context::Set` again on a context it keeps moves the key each time. `GetVersion` grows with the text, and an update that finds nothing moved allocates nothing.

## The screen

`TutorialOverlayComponent` drives the runner attached to the engine ("Control methods") and shows its step over a scene. The engine ships no node file; an app writes:

```xml
<node name="Tutorial" layer="100"><components>
  <component type="TutorialOverlayComponent"/>
  <component type="UICanvasComponent" source="assets/ui/tutorial.ui.xml" space="Screen" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" visible="false"/>
</components></node>
```

- **The node:** a top layer, so it lies over what it dims; the overlay before the canvas, so the plate lies over the dim (a warning otherwise). Write `visible="false"`: the overlay writes the canvas's `visible` only when it differs, so an idle one, in the editor too, changes nothing a scene save holds.
- **It calls `Update`** at each update of its scene, so the app does not, and asks the loop for another frame after a change of the runner (`Time/CLAUDE.md`). A condition that comes true with no frame is the app's to announce. The runner is asked of the hub at each use, never kept.
- **What shows:** while a step is active, the dim, the frame and the arrow, which the component draws itself in output pixels (`TutorialOverlayLayout` is their geometry), and the canvas, its plate in the region `tutorial.plate`. Waiting, idle, disabled or with no runner it shows nothing.
- **The file** `assets/ui/tutorial.ui.xml` is the screen; an app's file of the same name restyles it, with a plate in that region and the names `TutorialText`, `TutorialNext` (shown on a `confirm` step only) and `TutorialSkip`. Keep it a `source`: the overlay edits these elements, and inline ones would be saved with the scene. `TutorialText` gets `GetText` with its braces doubled, so the label shows it as it is.
- **Strings:** the engine ships no table; an app adds the keys `tutorial.next` and `tutorial.skip`.
- **Actions:** `TutorialNext` (`Confirm`), `TutorialSkip`, `TutorialStart` and `TutorialReplay` (the value is the tutorial's id), for the plate's buttons and an options screen of the same scene. An action is only noted, since a start and the end of a run connect and disconnect event subscriptions; the next update applies the last one in place of `Update`. A refusal is one warning.

## Input

While the overlay shows a step with `input="Target"`, a press, hover and wheel outside the target reach neither another handler nor the app's raw events. The overlay is a `UIInput` handler at its place in the draw order (`Input/CLAUDE.md`, "The walk"), the topmost of the scene by its layer: what an app draws above it still gets input.

- **What passes:** the target (its rect, not the padded frame; the right and bottom edges are outside, as in the UI hit test) and the hit-testable elements of the overlay's own screen, so Next, Skip and the plate work. A press held from before the step stays with its holder, and the release of a press nobody held reaches the app, though its motion outside the target does not; a press the gate took keeps its release.
- **Never a soft lock:** every doubt leaves the input open: no target on the output (missing, hidden, off screen), an overlay disabled or not drawn in the last pass, a run that changed since that draw (so nothing is held after a `Skip` or `Advance` until the next step is drawn), and a screen that takes no input or has no `TutorialSkip` button to press (one warning).
- **Pointer input only:** keys are not held back. An app that turns keys into actions asks the active step's `input` itself.
- `ui_click` and `click_at` walk the same handlers: a blocked `ui_click` answers `takenBy: "target"`.

## Progress

`TutorialProgress` is what the player has done, a reflected field the app puts into the state of its own save (`Save/CLAUDE.md`, "How an app uses it"). The engine opens no slot: the app decides where it lives and saves when `GetVersion` has moved. Load it while no tutorial runs (`Stop` first): a run decides what to pass over when it starts.

- **A record per tutorial:** its state, the step an unfinished run resumes at and the steps that were shown (a step is seen once it was active). The ids are `String`, compared as text, so a save cannot grow the pool.
- **Resume:** `Start` of an unfinished tutorial goes on at its step, or at the first step when the content no longer has it.
- **Shown once:** a step that was seen when the run started is passed over the first time the run meets it: its end rule runs, branches included, and it never waits. The step resumed at and a step with `repeat` are shown. A step the same run comes back to is shown, so a retry branch works and passing over cannot loop. A run left with nothing to show is completed inside the call that moved it, `Start` included.
- **Untrusted:** a record of a tutorial or a step the content does not have is kept (a newer build may know it); of two records of one id the first counts, and a replay forgets both.

## Events

`Start` subscribes once to each event the tutorial names and the end of the run (completed, skipped, stopped, the runner destroyed) ends the subscriptions. A delivery is only recorded (`TutorialDeliveries`): it moves nothing, calls nobody and allocates nothing, and the next `Update` decides. Events are emitted on the thread that updates the runner.

- **What a wait hears:** a `startEvent` since the step began to wait, a `doneEvent` since it became active. The `Update` that looks takes the delivery when the condition holds then (`when` for a start, `done`, if written, for the end) and drops it when it does not: the condition filters the event.
- **One delivery, one wait:** what came after a delivery that was taken counts for the next wait even before the next `Update`, the `doneEvent` of a step that its first look makes active included. So two discards in one frame finish two steps in a row, and a step that starts and ends on one event needs it twice.
- **A step that ends otherwise** (`done`, `Confirm`, `Advance`) leaves nothing behind: the next wait hears what comes afterwards.
- **Bounded:** between two updates a fixed number of deliveries of each event is held; more are dropped.

## Situations

A tutorial asks for a hand or a board without knowing the app: `ITutorialHost::HasTutorialSituation` and `PrepareTutorialSituation`, both false until the app overrides them.

- `Start` and `Replay` refuse a tutorial that names a situation the host has not (`missing_situation`), before anything changes.
- The host prepares once when the step begins to wait, a resume included, a passed-over step not. The runner is already at the step, so an event the host emits then is heard by its wait; what it can do there is "Events", "One delivery, one wait" (a `doneEvent` emitted in the hook can count).
- The host may `Skip` or `Stop` from inside the call, and its answer is then ignored. A false answer otherwise ends the run as `Stop` does, with one error in the log; when `Start` made that call it answers `situation_failed`.

## Control methods

An app that wants its tutorial driven attaches its runner to `CoreManager::GetTutorials()` (`TutorialRunner::AttachTo`). The hub holds one runner: a later attach replaces it, `Detach` and the runner's destructor take it away, and a hub that dies first is forgotten by its runner. `RegisterTutorialControl` (`TutorialControl.h`) offers it to tools; every method answers the state after it.

- `tutorial_state` (quiet): `{attached, confirm?, input?, phase, step?, stepCount?, stepIndex?, target?, text?, tutorial?, tutorials: [{id, state}]}`. `phase` is `idle`, `waiting` or `active`; `confirm`, `step`, `stepCount`, `stepIndex` and `tutorial` are there while a tutorial runs, `input` while a step is active, `text` while that step says something. `state` is `new`, `inProgress`, `completed` or `skipped`. With no runner it is not an error: `attached` false, `idle`, no tutorials.
- `input` is `all` or `target`, as the step is written. `target` is `{x, y, w, h}` in render output pixels over the active scene ("Targets"), so `click_at` on its centre hits it; left out when the step has none, it is missing or there is no scene. A missing target blocks nothing: `input` without `target` is free input.
- `tutorial_start {id, replay?}`: `Start`, or `Replay` with `replay` true. A `replay` that ends in `situation_failed` has forgotten the old record.
- `tutorial_advance`: `Advance`. **It does not perform what the step asks of the player**: the app stays as it was, so a later step may meet a state it did not expect.
- `tutorial_skip`: `Skip`.
- **Codes:** `no_tutorial` (nothing attached), `invalid_params`, `unknown_tutorial`, `tutorial_busy`, `tutorial_finished`, `missing_situation`, `situation_failed`, `not_running`.
- A call changes the runner at once, but a step becomes active, with its text, only at an `Update` of the app: with the manual clock send a `step` after it.
