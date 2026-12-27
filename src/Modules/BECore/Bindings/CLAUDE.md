# Bindings: events that call methods, described in data

An app writes "on this event, when this holds, call this method" in a `<Bindings>` document instead of a C++ handler. Nothing here knows an app: the levels, the events and the methods are found by the reflection. The shipped example is the demo's `tools/demo/config/DemoBindings.xml`.

| File | Holds |
|------|-------|
| `BindingData.h` | the document as written (`BindingsDocument`, `BindingRule`, `BindingMachine`) |
| `LinkedBindings.h/.cpp` | `LinkBindings` and the linked form |
| `BindingsLibrary.h/.cpp` | `ReadBindings` (a deserializer), `LoadBindings` (a config by name), `CheckBindingsFolder` |
| `BindingRunner.h/.cpp` | `BindingRunner` and its `IBindingHost`: the linked bindings at work |
| `BindingSources.h/.cpp` | `GetBindingSources()`: the objects registered under the names of levels |
| `BindingsComponent.h/.cpp` | the host of a runner in a scene |
| `BindingUi.h/.cpp` | `BindingUi`: the engine's object every document can call |
| `BindingsControl.h/.cpp` | the control method `bindings_state` |

## The format

```xml
<Bindings>
  <context ui="GameUi" view="TableFacts"/>
  <formulas><formula name="rich" expr="view.score > 100"/></formulas>
  <bindings>
    <binding id="options" on="ActionEvent" when="event.action == 'Options'" call="ui.OpenOptions"/>
    <binding on="ui.counter.changed" when="rich" call="ui.ShowNumber" args="'score', event.value"/>
  </bindings>
</Bindings>
```

- `context` and the optional `formulas` come first: both are read in declaration order (`Values/CLAUDE.md`).
- `on`: a name without a dot is a global event type (an `EventBase` with `BE_EVENT`, `Events/CLAUDE.md`, "By name"); `level[.path].member` is an event member (`BE_EVENT_FIELD`) of an object.
- `call`: `level[.path].Method`, a `BE_FUNCTION` that is `callable` and has `invokeValues` (`Reflection/CLAUDE.md`). Its result is discarded.
- A `path` of `on` and `call` crosses fields held by value only: a binding finds its object by a level and an offset, so a pointer, a list, a map or an optional on the way is refused.
- `args`: one expression per parameter, in order, separated by the commas outside parentheses, brackets and strings; at most `kMaxBindingArguments`. A parameter of a type a program computes takes a formula of exactly that type. Any other (`String`, a list, a struct) takes only a whole field path of the same type, and the field itself is passed.
- `when`: a `bool` formula; not written, it holds.
- The level `event` is the delivered event (or the payload of a member) in `when` and `args`. The linker adds it after the document's levels, so a document declares no level of that name, and one whose bindings or transitions have an `on` does not fill the context to its limit. It is nothing to subscribe to or call on, and a named formula cannot read it: the formulas are checked against the document's context alone.
- `id` is optional and unique; a message names the binding by it.

## Editing a document

The editor's `doc_*` methods open any file whose document element is `Bindings`, whatever its stem: `BindingsLibrary.cpp` registers an `EditableConfig<BindingsDocument>` by root element (`Cook/CLAUDE.md`, "Editable configs") and a `ConfigCheck<BindingsDocument>` that runs `LinkBindings`. The check is kept by type, so an app's own `CookableConfig<BindingsDocument>` gets it too. `doc_save` refuses a document that does not link (`save_failed` with the problems, the file untouched, the edits kept) and `content_validate` lists the same problems; the types a document names must be registered in the editor's program, so the editor of an app that lacks one reads the file as text.

- `bindings` and `machines` are lists of the root, written `<binding>` and `<machine>`; `states`, `enter`, `exit` and `transitions` of a machine added whole are written `item`, which the reader takes as well.
- `context` and `formulas` are declarations without members (`ConfigEditor/ConfigDeclarations.h`): `doc_get` and `doc_put` take each whole, as an object of level to type and of name to expression, in their order, and no path goes below. A put is refused (`invalid_params`) when the formulas would not check against the context, because the document could not be read again; what only the link knows, such as a rule whose level went, is `doc_save`'s to refuse. A save writes a changed `<context>` in the list form and keeps an unchanged one as written.
- A save writes a changed top-level field whole (`bindings` or `machines`), so the layout of a machine after an edit is the writer's, not the file's.

## State machines

```xml
<machines>
  <machine id="screen" initial="menu">
    <states>
      <state id="menu">
        <enter><action call="ui.ShowMenu" args="true"/></enter>
        <exit><action call="ui.ShowMenu" args="false"/></exit>
        <transitions>
          <transition to="over" when="view.matchOver"/>
          <transition to="options" on="ActionEvent" when="event.action == 'Options'"/>
        </transitions>
      </state>
    </states>
  </machine>
</machines>
```

`machines` follows `bindings`. An `action` has `call`, `args` and an optional `when`, as a binding without `on`: it has no level `event`. A `transition` has `to` and `on`, `when` or both. Machines and states have unique ids, and `initial` and `to` name a state of the same machine.

## The linked form

`LinkedBindings` is immutable and shared. Nothing is looked up or parsed when an event arrives:

- `sources` lists each distinct event once (a global type, or an object and its member), and a binding or a transition names its source by position; a transition names its target state the same way.
- An object is a level and an offset to the subobject of the type that **declares** the method or the member: that address is what `invokeValues` takes.
- An argument is an `EffectOperand` (evaluate it into an image and pass the image's address) or a field (pass the field's address).
- The level numbers are the document's, and `event` follows them (`EventLevel()`), so one `Context` with no declaration serves every binding.
- `when.Reads()` and `BindingCall::reads` say which levels must hold an object before a rule may run; `LinkedMachine::reads` is that of all its rules.

## The runtime

`BindingRunner` (made with `New`) runs one `LinkedBindings` for an owner that implements `IBindingHost`: the object of a level now, whether events count and, when it can leave its place without saying so, whether it is still alive. It keeps no object between uses.

- One subscription per source, whose handler runs the bindings of that source in document order: separate subscriptions have no order to rely on (`Events/CLAUDE.md`, "Delivery rules").
- A binding runs when every level it reads or calls has an object; else it is skipped, counted (`Counts`) and warned about once. An object of another type than the level's, or of no type derived from it, counts as none. A method that is not `const` is not called on a const object, also a skip.
- Global events are subscribed to at construction. Events of objects are subscribed to by `Refresh()`, which the owner calls between deliveries: it subscribes when the object appears, and again when its address changed or the subscription died with it. A const object is not listened to.
- A call may do anything. The runner holds itself while a delivery runs; after `Detach()`, once nobody else holds it, or once its host is not alive, it calls nothing more; the delivery of an object's event ends when that object dies, since the payload may belong to it; an owner that stops counting events ends it too.
- Deliveries inside one another are bounded by `kMaxBindingDepth` (a call that emits the event it answers); the one beyond is dropped, with one error per runner.
- In a steady run the runner itself allocates nothing: a delivery, an `Update()`, a `Refresh()` that finds nothing new.
- `Counts` and `MachineStatus` are what there is to see of a run. The host is also told of every state a machine enters, since an event may move one when no update follows.
- `Inherit` takes the machines of an older runner over where they are, without enter actions: a document read again must not repeat what a state did to the app.
- `Resume` puts one machine, by id, into a state as a started one with its counts; `Inherit` is written over it, so a reload and a state dump load share the rule.

### Machines at run time

- A machine starts at the first `Update()` that finds an object at every level it reads or calls: it enters `initial`. Later a level may go: a transition that cannot read it does not apply, an action that cannot is skipped, each warned about once.
- An event is offered to the machines after its plain bindings, in document order: a machine takes the first transition of its current state with that source whose `when` holds, at most one per delivery.
- A transition without `on` is looked at by `Update()`, which moves a machine one step (its start, or one transition): a cycle of conditions that hold takes one per update and hangs no frame.
- A transition runs the exit actions of the state, changes the state, then runs the enter actions; one to the current state does all three. While the exit actions run the machine takes no event (counted as ignored, one warning). The state changes before the enter actions, so an event one of them causes may move the machine on, and the rest of them is not run.
- A transition that has begun is finished even if the object that sent its event dies in it; only a runner that is detached or dropped stops between its actions.
- `Update()` is true when a machine entered a state since the last call, also through an event: the new state was not polled yet, so the owner asks for another frame.

## The component

`<component type="BindingsComponent" document="X"/>` runs the config `X` on its node (`content_validate`: a name that is no config is a `Reference` error, `drawer(config)`). Its events count while it is enabled, its node is in the tree of the active scene and the scenes are not edited; it refreshes and updates the runner at the scene update and asks for a frame when a machine moved. A call may remove or destroy it.

Where the object of a level comes from, in this order:

1. a level of the type `BindingUi`: the component's own;
2. a source registered under the level's name ("Sources"), also while its provider gives nothing;
3. a type derived from `IComponent`: the first such component on the own node, else the first of the scene in tree order.

A level that still has no object after the first update is warned about once.

The document is read at attach and again at the update after a change of the config or of the field `document`. A refused one leaves the running one. The same document read again keeps every machine whose current state it still has (`Inherit`).

A state dump keeps the machines that have started (state, `transitions`, `ignored`) under the name of their document, and a load resumes them: no enter action runs, so the restored variables stay. It applies them only to a document of that name; a machine the dump does not have, or whose state the document has lost, starts as a new one. `calls` and `skips` of the bindings are not kept.

`Use(linked)` and `UseConfigs(configs)` are for tests, which mount no config of an app.

## The `ui` object

By convention the level `ui` is of the type `BindingUi`. Its methods work on the scene of the component:

| Method | Does |
|--------|------|
| `SetCanvasVisible(node, visible)` | every canvas on a node of that name |
| `SetElementVisible(element, visible)` | in every canvas, its first element of that name; one that says so already is not laid out again |
| `SetElementState(element, state, on)` | in every canvas, the named state of its first element of that name (`.claude/rules/ui-states.md`) |
| `SetVar(name, value)`, `SetVarBool`, `SetVarInt`, `SetVarFloat` | a variable of `UIVars` |
| `SetVolume(bus, level)`, `SetMuted(bus, muted)` | a level of the mixer, `master`, `sfx`, `music` or `ui` (`Audio/CLAUDE.md`); `level` is the slider position, clamped to 0 to 1, and `muted` is `true` or `false` |
| `SetTheme(theme)` | the UI theme (`.claude/rules/ui-controls.md`, "Themes") |
| `TakeBack()` | takes the Back of a delivery of `BackEvent` (`mobile/CLAUDE.md`), so the app does not quit: a rule `on="BackEvent"`, or an exit action of the state its transition leaves. Outside a Back it does nothing |
| `Act(action, value)` | emits `ActionEvent`, as a widget does |
| `OpenWindow(window)`, `CloseWindow(window)`, `QueueWindow(window, value)`, `ClearWindows()` | the windows and pop-ups of `UIWindows` (`.claude/rules/ui-windows.md`) |

A canvas or element name that finds nothing is one warning, and so is a level, a theme or a value that does not read, which changes nothing. Their parameters are text, since a control sends text (`args="'music', event.value"`).

A rule reads the sound and the theme as read-only fields of `ui`: `theme` (empty in an app with no themes), `masterVolume`, `sfxVolume`, `musicVolume`, `uiVolume`, `masterMuted`, `sfxMuted`, `musicMuted` and `uiMuted`. They are what the services say when the rule gathers its levels, so a rule sees what an earlier one of the same event set. `SetVarFloat` puts a volume into the variable a slider is bound to: `args="'music', ui.musicVolume"`.

## Sources

`GetBindingSources()` is a `PanelDataSources` of its own (`Widgets/PanelAssets/CLAUDE.md`, "Reading a bound value"): the owner of an object registers it under the name a document uses for the level and keeps the handle. The runner does not read it: its host decides where the object of a level comes from. The engine registers one source, `app`: the active app by its most derived type (`Apps/CLAUDE.md`).

## Seeing the state

- The control method `bindings_state` answers `{sets: [{node, document, loaded, machines: [{id, started, state?, transitions, ignored}], bindings: [{id?, calls, skips}]}]}`: one set per `BindingsComponent` of the active scene, `node` being its node's path. No scene or no component is an empty `sets`.
- The read-only field `machines` of the component (`{machine, state}`) shows the same states to the inspector, `scene_get` and `get_property`. It is written as a state is entered, so it is current without an update, and it is no part of a scene file. It mirrors the runner: a write of it (a state dump holds the field, and its file may be older than the document) is replaced by what runs.

## Checking an app's files

`CheckBindingsFolder(configFolder)` reads and links every `*.xml` below the folder whose document element is `Bindings` and returns the problems. An app calls it from one test: the types its documents name are registered in its test executable, and the sources need not be there, since the link needs the types alone.

## Cooking

An app registers `CookableConfig<BindingsDocument>` for each stem, with strict values as the read has them (`Cook/CLAUDE.md`, "Registering a config"). The cook runs none of the link checks: `CheckBindingsFolder` is what finds a wrong name before a release.

## Errors

A document with any problem is refused as a whole, and every problem is reported as `Bindings '<document>': <where>: <what>`; `<where>` names a binding, or a machine, its state and the transition or action. The read is strict (values, unknown keys); when it fails, only its errors are reported, since a half-read document would add noise to the link. `LoadBindings` also refuses an XML config whose document element is not `Bindings`, and a cooked one stamped as another type, which a read by name would take for an empty document.

Some global events cannot be bound, and the message says why: `SceneUpdateEvent` and `SceneFixedUpdateEvent` (a document is not called every frame; it polls with a transition without `on`) and `AssertEvent` (threads share it). `SceneSimulationEvent` is not refused, since documents may name it.
