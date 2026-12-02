# Tutorial: guided steps described in data

A game's tutorial is a document: tutorials of steps, each with conditions over objects of the game (`Values/CLAUDE.md`) and events by name. Nothing here knows a game or draws.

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
- `next` and a branch's `to` name a step of the same tutorial or `end`, which no step may take as its id. An empty `next` is the step that follows.

## Loading

`ReadTutorialLibrary` takes any deserializer, `LoadTutorialLibrary` a config by name. **Any error refuses the whole document**: a field that failed to load keeps its default, and the default of `when` is true, so a half-read tutorial would run past the condition it lost. For the same reason the read is strict about booleans and numbers. A finding (an unknown key, a misspelt `<when>` among them) is a warning unless the deserializer's diagnostics make it an error (`--strict-config` for a config). After a clean read every problem of the checks above is reported, one message each, naming the tutorial and the step.

## The runner

`TutorialRunner` runs one tutorial of a library at a time. The game implements `ITutorialHost` and calls `Update` once a frame; the runner draws nothing and takes no input.

- **Borrowed:** the library and the host outlive the runner. The host builds its `Context` over the library's `context` field, so the library is not moved after that.
- **Phases:** `Idle`; `Waiting` until the step's `when` holds; `Active` until the step is done. `Update` makes at most one change of phase, so every phase is seen for a frame, and a steady one allocates nothing. `GetVersion` grows with every change of phase, step or tutorial.
- **A condition holds only when it can be read:** with no context, or no object at a level the value reads, it is false. A literal needs no context. The host's context getter only answers and never calls the runner back.
- **Done:** `done` ends an active step once it holds; `Confirm` ends an active step with `confirm`; a step with `confirm` alone waits for it. The runner listens to no event yet, so a step with a `startEvent` never leaves `Waiting` by `Update`, and one with a `doneEvent` is not ended by its `done`.
- **Next:** at the end of a step the first branch whose `when` holds names the step that follows, else `next`, else the step written after it. `end`, or past the last step, completes the tutorial. A branch may go back.
- **Leaving:** `Skip` is the player's choice and ends the tutorial as skipped; `Stop` leaves it unfinished (a scene change). `Advance` is for tools and QA: it ends the current step, waiting or active, as if it were done, end rule included.
