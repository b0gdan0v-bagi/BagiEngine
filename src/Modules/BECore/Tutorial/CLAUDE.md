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

- **Borrowed:** the library, the host and the progress outlive the runner. The host builds its `Context` over the library's `context` field, so the library is not moved after that.
- **Phases:** `Idle`; `Waiting` until the step's `when` holds; `Active` until the step is done. `Update` makes at most one change of phase, so every phase is seen for a frame, and a steady one allocates nothing. `GetVersion` grows with every change of phase, step or tutorial.
- **A condition holds only when it can be read:** with no context, or no object at a level the value reads, it is false. A literal needs no context. The host's context getter only answers and never calls the runner back.
- **Done:** `done` ends an active step once it holds; `Confirm` ends an active step with `confirm`; a step with `confirm` alone waits for it. The runner listens to no event yet, so a step with a `startEvent` never leaves `Waiting` by `Update`, and one with a `doneEvent` is not ended by its `done`.
- **Next:** at the end of a step the first branch whose `when` holds names the step that follows, else `next`, else the step written after it. `end`, or past the last step, completes the tutorial. A branch may go back.
- **Leaving:** `Skip` is the player's choice and ends the tutorial as skipped; `Stop` leaves it unfinished (a scene change). `Advance` is for tools and QA: it ends the current step, waiting or active, as if it were done, end rule included.
- **Starting:** `Start` is refused for a finished tutorial (completed or skipped); `Replay` forgets what is known and starts. A refused `Replay` forgets nothing.

## Progress

`TutorialProgress` is what the player has done, a reflected field the game puts into the state of its own save (`Save/CLAUDE.md`, "How a game uses it"). The engine opens no slot: the game decides where it lives and saves when `GetVersion` has moved. Load it while no tutorial runs (`Stop` first): a run decides what to pass over when it starts.

- **A record per tutorial:** its state, the step an unfinished run resumes at and the steps that were shown (a step is seen once it was active). The ids are `String`, compared as text, so a save cannot grow the pool.
- **Resume:** `Start` of an unfinished tutorial goes on at its step, or at the first step when the content no longer has it.
- **Shown once:** a step that was seen when the run started is passed over the first time the run meets it: its end rule runs, branches included, and it never waits. The step resumed at and a step with `repeat` are shown. A step the same run comes back to is shown, so a retry branch works and passing over cannot loop. A run left with nothing to show is completed inside the call that moved it, `Start` included.
- **Untrusted:** a record of a tutorial or a step the content does not have is kept (a newer build may know it); of two records of one id the first counts, and a replay forgets both.
