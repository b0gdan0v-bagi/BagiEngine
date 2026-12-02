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
- `startEvent` and `doneEvent` name events that can be subscribed by name (`Events/CLAUDE.md`, "By name").
- `next` and a branch's `to` name a step of the same tutorial or `end`, which no step may take as its id. An empty `next` is the step that follows.

## Loading

`ReadTutorialLibrary` takes any deserializer, `LoadTutorialLibrary` a config by name. **Any error refuses the whole document**: a field that failed to load keeps its default, and the default of `when` is true, so a half-read tutorial would run past the condition it lost. For the same reason the read is strict about booleans and numbers. A finding (an unknown key, a misspelt `<when>` among them) is a warning unless the deserializer's diagnostics make it an error (`--strict-config` for a config). After a clean read every problem of the checks above is reported, one message each, naming the tutorial and the step.
