# Bindings: events that call methods, described in data

A game writes "on this event, when this holds, call this method" in a `<Bindings>` document instead of a C++ handler. Nothing here knows a game: the levels, the events and the methods are found by the reflection.

| File | Holds |
|------|-------|
| `BindingData.h` | the document as written (`BindingsDocument`, `BindingRule`) |
| `LinkedBindings.h/.cpp` | `LinkBindings` and the linked form |
| `BindingsLibrary.h/.cpp` | `ReadBindings` (a deserializer), `LoadBindings` (a config by name) |
| `BindingRunner.h/.cpp` | `BindingRunner` and its `IBindingHost`: the linked bindings at work |
| `BindingSources.h/.cpp` | `GetBindingSources()`: the objects registered under the names of levels |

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
- The level `event` is the delivered event (or the payload of a member) in `when` and `args`. The linker adds it after the document's levels, so a document neither declares a level of that name nor fills the context to its limit. It is nothing to subscribe to or call on, and a named formula cannot read it: the formulas are checked against the document's context alone.
- `id` is optional and unique; a message names the binding by it.

## The linked form

`LinkedBindings` is immutable and shared. Nothing is looked up or parsed when an event arrives:

- `sources` lists each distinct event once (a global type, or an object and its member), and a binding names its source by position.
- An object is a level and an offset to the subobject of the type that **declares** the method or the member: that address is what `invokeValues` takes.
- An argument is an `EffectOperand` (evaluate it into an image and pass the image's address) or a field (pass the field's address).
- The level numbers are the document's, and `event` follows them (`EventLevel()`), so one `Context` with no declaration serves every binding.
- `when.Reads()` and `BindingCall::reads` say which levels must hold an object before a binding may run.

## The runtime

`BindingRunner` (made with `New`) runs one `LinkedBindings` for an owner that implements `IBindingHost`: the object of a level now, and whether events count. It keeps no object between uses.

- One subscription per source, whose handler runs the bindings of that source in document order: separate subscriptions have no order to rely on (`Events/CLAUDE.md`, "Delivery rules").
- A binding runs when every level it reads or calls has an object; else it is skipped, counted (`Counts`) and warned about once. An object of another type than the level's, or of no type derived from it, counts as none. A method that is not `const` is not called on a const object, also a skip.
- Global events are subscribed to at construction. Events of objects are subscribed to by `Refresh()`, which the owner calls between deliveries: it subscribes when the object appears, and again when its address changed or the subscription died with it. A const object is not listened to.
- A call may do anything. The runner holds itself while a delivery runs; after `Detach()`, or once nobody else holds it, it calls nothing more; the delivery of an object's event ends when that object dies, since the payload may belong to it; an owner that stops counting events ends it too.
- Deliveries inside one another are bounded by `kMaxBindingDepth` (a call that emits the event it answers); the one beyond is dropped, with one error per runner.
- A delivery and a `Refresh()` that finds nothing new allocate nothing.

## Sources

`GetBindingSources()` is a `PanelDataSources` of its own (`Widgets/PanelAssets/CLAUDE.md`, "Reading a bound value"): the owner of an object registers it under the name a document uses for the level and keeps the handle. The runner does not read it: its host decides where the object of a level comes from.

## Errors

A document with any problem is refused as a whole, and every problem is reported as `Bindings '<document>': <where>: <what>`. The read is strict (values, unknown keys); when it fails, only its errors are reported, since a half-read document would add noise to the link. `LoadBindings` also refuses an XML config whose document element is not `Bindings`; a cooked one has no element name and is read as it is.

Some global events cannot be bound, and the message says why: the scene's update events (its update list delivers them, not the channel a subscription by name reaches) and `AssertEvent` (threads share it).
