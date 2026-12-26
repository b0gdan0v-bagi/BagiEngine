# Events Module Guidelines

## Overview

Every event type has its own channel of listeners and its own queue (CRTP `EventBase<T>`), so there is no central bus to register with. The channel (`EventChannel.h`, header-only because `BECoreModule` emits events without linking `EventsModule`) is a type-erased list of (instance, invoker) pairs.

**Delivery rules** (pinned by `EventDispatchSemanticsTest` and `EventChannelTest`):
- `Emit` calls the listeners from the **last subscribed to the first**, over the count at its start: a listener subscribed by a handler is called from the next `Emit`. A nested `Emit` is delivered at once.
- (handler, instance) is a listener's identity: subscribing the pair again moves it to the end, and a connection disconnects by the pair, not by a token. A disconnect moves the **last** listener into the freed slot, so the order of the others changes.
- A channel is for **one thread**. The exception is `AssertEvent` (any thread may fail an assert): it hides `Emit` / `Subscribe` / `Unsubscribe` / `UnsubscribeAll` with versions that take one recursive lock of its own (`BECore/CLAUDE.md`, "Assert").
- `Update()` delivers what was queued when it started, in order; an event that a handler enqueues waits for the next `Update()`.
- `EventsQueueRegistry::UpdateAll()` runs the updates registered when it started: a type a handler enqueues for the first time registers during the pass and is first updated by the next `UpdateAll()`.
- The queue registry (`EventsQueueRegistry`) keeps plain function pointers, not a `MoveOnlyFunction`: that header includes the assert macros, which emit events, so `EventBase.h` could not include it. An update is `[]() { Derived::Update(); }` and needs no capture.
- `SceneUpdateList` (the scene's update events) follows the same pass rules with a stable order: last added first, count at the start, a removal inside a run leaves a tombstone and the outermost run compacts, so the order of the others never changes.
- A disconnect inside a handler does not crash or skip the others (the entry is marked and the list compacted after the outermost dispatch); still avoid it, the order after it is not a contract.

## Event Structure

Derive from `EventBase<T>`:
- Simple event: `struct MyEvent : EventBase<MyEvent> {};`
- With data: add fields **and a constructor**. `Emit(args...)` builds the event with `Derived{args...}`, and an `EventBase` event is not an aggregate (`BaseEvent` has a virtual destructor), so the constructor must match the arguments (see `ActionEvent`).
- For reflection/serialization of an event, add `BE_EVENT(MyEvent)` (see `.claude/rules/reflection-events.md`).

## Subscription API

Subscribing is possible **only through `SubscriptionHolder`**: `EventBase::Subscribe` takes a `PassKey<SubscriptionHolder>`, so calling `MyEvent::Subscribe<...>(this)` from your own code does not compile.

```cpp
class MyWidget : public IWidget {   // IWidget and IRenderer already derive from SubscriptionHolder
    bool Initialize(IDeserializer&) override {
        Subscribe<RenderEvents::NewFrameEvent, &MyWidget::OnNewFrame>(this);
        return true;
    }
    void OnNewFrame();
};
```

- Connections are held by the object and dropped in its destructor; `SubscriptionHolder::UnsubscribeAll()` drops them early. A holder is neither copied nor moved: a connection is bound to the address that subscribed.
- The connections live apart from the holder, in pooled blocks of `kConnectionsPerBlock` (`BECore/Memory/SubscriptionLinks.cpp`): a holder is a pointer larger, subscribed or not, and a subscription reaches no heap but for a new page of the pool (`SubscriptionAllocationTest`); the event channel's listener list still grows at a new peak of listeners. The holder is the base of `IComponent`, `IWidget` and `IRenderer`, and a pass over very many components is as fast as they are small (the fields of `TransformComponent.h` say where it breaks), so nothing moves back into it; a base that grows is a decision of the owner's.
- `MyEvent::Unsubscribe<&Handler>(instance)` / `MyEvent::UnsubscribeAll(instance)` are the static counterparts for a single event type.

## Emitting API

| Method | Behavior |
|--------|----------|
| `MyEvent::Emit(args...)` | Immediate (synchronous) |
| `MyEvent::Enqueue(args...)` | Queued; the first `Enqueue` registers the event's `Update()` in `EventsQueueRegistry` |
| `MyEvent::Update()` | Dispatches the queue of this event type |

`EventsQueueRegistry::UpdateAll()` runs once per frame from `CoreManager::OnGameCycle`, after the widgets' `Update()`. Do not call `Update()` by hand.

## By name

For a caller with no event type at compile time (the control API, a script). `BE_EVENT` + `EventBase<T>` is what it needs: `TypeInfo::events` (`EventOps`, `BECore/Reflection/EventOps.h`) holds plain thunks to the channel and queue of the type, set by `MakeTypeInfo` for a type that derives `EventBase`, null for a data-only `BE_EVENT`. The facade is `Events/EventsByName.h`, over `TypeRegistry::Find(StringView)`.

- `EventSubscriptions::Subscribe(name, handler)` is the by-name `SubscriptionHolder`: the handler gets an `EventView` (`Save(ISerializer&)`, `As<T>()`, `Address()` for a reader that linked the offsets of the fields) valid during the call, the order is the channel's, the subscriptions end in the destructor. One heap node per subscription, none per delivery.
- `EmitByName` / `EnqueueByName(name, fields, options)` make the event from a reader (strict values and diagnostics `Error` for the call, put back after; a refused read delivers nothing and leaves its errors in the reader) and reach by-name and plain subscribers alike. The thunk copies the event into `Emit` / `Enqueue`.
- The control API (`subscribe_event`, `emit_event`) makes an event from client fields only if it declares `kClientEmittable = true`: an event may hold what the reflection does not see (a pointer, a span), which a reader leaves null. A global event's flag is `EventOps::clientEmit`; a member of an object's is `EventFieldDesc::clientEmit`, on the member's descriptor because the payload there is no `EventBase` and has no `EventOps`. `EmitByName` itself does not check it.
- `EventSubscriptions::LiveCount()` counts the subscriptions that can still be called; `Count()` also holds those of an object that died. The control API asks it to tell a dead object's subscription from a live one.
- Statuses (`EventByNameStatus`, every one changes nothing): `unknown_event`, `not_dispatchable` (subscribe too), `not_emittable` (no default or copy constructor: it can be subscribed to, not made), `bad_fields`, `interning`, and for an object's event `no_object`, `const_object`. The name and the fields are client text: the name is looked up and quoted cut (`ShownName`), never interned; a type that holds a `PoolString` anywhere (`TypeInterns`) is refused before the first read unless `EmitOptions::allowInterning`.
- **An event of an object** (`BE_EVENT_FIELD ObjectEvent<Payload> _clicked;`, `BECore/Reflection/ObjectEvent.h`, `Reflection/CLAUDE.md`): `Subscribe(TypedRef, event, handler)` and `EmitByName(TypedRef, event, fields, options)` take the same `EventView`, holder and statuses; the member is found in the object's type and its ancestors (`TypeRegistry::FindEvent`), the payload needs no `EventBase`, there is no `Enqueue` (an object has no queue). A `const` ref is `const_object` for both (they change the object's listeners or run its code), an empty one `no_object`; `unknown_event` also means the payload type is not registered. The order is the rule of the channel (last subscribed first) among by-name and raw listeners of that member alike, but the member's channel is an `ObjectEventChannel`, not an `EventChannel`: the **object may die in a handler** (the delivery stops there, the holder's nodes have nothing to reset, `EmitByName` touches nothing afterwards) and the object's death ends its subscriptions.
- **Reentrancy:** a handler may subscribe, call `UnsubscribeAll()` on its own holder or destroy the holder (a node whose handler runs is orphaned and destroyed when its last call returns, so the running function is never destroyed under itself). A subscription made in a handler is called from the next emit.
- An event that threads share (`AssertEvent`) must not be reachable by name without its lock: the thunks use the plain unlocked channel.
- `EmitByName("SceneUpdateEvent")` goes through `Emit`, so it reaches plain subscribers only, not the scene's `SceneUpdateList` that `Scene::Update()` runs.
- `SceneEvents.h` and `InputEvents.h` are reflected through their `.cpp` (the engine's `reflection_targets.json` lists this folder); a header here with `BE_EVENT` needs its `.gen.hpp` included by a `.cpp` of the module.

## The node of an event

A field of the type `NodeId` (`BECore/Reflection/NodeId.h`, `SceneNode::GetNodeId()`) names a node where an event may outlive it: a number on the control API (the node id of `scene_tree`, 0 none), a node value or `nil` to a script, which looks it up in its own scene; one that is gone answers as a removed node.

`ActionEvent::node` is the node that sent the action: of a clickable, of a collider for its contact actions, of a board for its gestures, of an RmlUi document, and for any control of a canvas the canvas's node. It is none where no node did it (a key, a binding, a client). A new emitter of a node passes it, read before the emit (a handler may destroy the sender); a control passes `UIElement::canvasNode`.

## Event Categories

| File | Purpose |
|------|---------|
| `ApplicationEvents.h` | App lifecycle (`QuitEvent`, `ApplicationCleanUpEvent`) |
| `RenderEvents.h` | Rendering (`NewFrameEvent`, `RenderPresentEvent`, `ImGui*Event`, `DeviceResetEvent`, `DeviceRestoredEvent`: `SDL/CLAUDE.md`) |
| `InputEvents.h` | Input (`ActionEvent`, "The node of an event"; with `BE_EVENT`: subscribed to and read by name, never made by name, since it has no default constructor), `BackEvent` (a Back nothing else took, `mobile/CLAUDE.md`) |
| `SceneEvents.h` | Scene (`SceneUpdateEvent` and `SceneFixedUpdateEvent` carry `deltaTime`), declared with `BE_EVENT`. Global, not per scene: components subscribe with `IComponent::SubscribeInScene`. For the two update events that registers in the scene's `SceneUpdateList`, run by `Scene::Update()` (a hand `Emit()` reaches plain `Subscribe`rs only); for the others only the active scene's react (`BECore/Scene/CLAUDE.md`). Drawing is not an event: `Scene::Draw()` runs the draw system in sorted order: it draws the quad and the sprite itself and calls `IComponent::OnDraw()` of the other components |
| `AnimationEvents.h` | `AnimationClipEvent` (`event`, `clip`, `layer`, and the node as a plain member): an `AnimatorComponent` played past an authored moment of a clip (`BECore/Scene/Spatial/CLAUDE.md`, "The animator"). Subscribed to by name, never made by name |
| `SkeletonEvents.h` | `SkeletonClipEventFired` (`event`, `clip`, `track`, the three payload values of the file's clip event, and the node as a plain member): a `SkeletonComponent` played past an event of a clip (`BECore/Skeleton2D/CLAUDE.md`, "Playing"). Subscribed to by name, never made by name. Not called `SkeletonClipEvent`: the type registry finds a type by its simple name and that is the file format's struct |
| `ModelEvents.h` | `ModelReloadedEvent{path}`: a changed `.glb` replaced the cached model; `BECore/Model/CLAUDE.md`, "Reload of a changed file" |
| `ConfigEvents.h` | `ConfigChangedEvent{name, cause}`: a cached config document changed or appeared (file edited or made on disk, `SaveConfig`, `ReloadConfig`, `NotifyConfigChanged`); `ConfigReloadFailedEvent{name, reason}`: a changed file could not be used and the old document is kept, or a new file could not be loaded and the config stays absent; `BECore/Config/CLAUDE.md`, "Hot reload" |
| `SDLEvents.h` | Raw SDL input and window events (`BECore::SDLEvents`), emitted by the SDL module (`SDL/CLAUDE.md`, "Input and window metrics"). Here so that `BECore` reads them without including that module |

Other modules define their own events next to their code (for example `LogEvent` in `BECore/Logger`, `AssertEvent` in `BECore/Assert`).

## Best Practices

### DO
- Subscribe through `SubscriptionHolder` so lifetime is automatic.
- Use `PoolString` for string data.
- Keep events small (only necessary data).
- Prefer `Emit` over `Enqueue` unless the handler must run later in the frame.

### DON'T
- Store pointers to temporary objects in events.
- Emit events from constructors.
- Create circular event dependencies.
- Connect or disconnect inside an event handler unless you must (a coroutine awaiter does): the order of delivery after it is not a contract.
