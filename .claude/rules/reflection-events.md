---
paths:
  - "**/*Event.h"
  - "**/*Events.h"
  - "tests/BECore/ReflectionEvent*"
---

# Reflection Events Guidelines

## Overview

`BE_EVENT` is a lightweight reflection macro for event types: static type metadata, field iteration and non-virtual `Serialize` / `Deserialize`, with no virtual dispatch and no vptr of its own. It is independent of `EventBase<T>` (the dispatch side, see `src/Modules/Events/CLAUDE.md`).

## BE_EVENT vs BE_CLASS

| Feature | BE_EVENT | BE_CLASS |
|---------|----------|----------|
| **Memory overhead** | 0 bytes (no vptr) | adds a vptr unless the class already has virtual methods |
| **GetStaticTypeMeta()** | yes | yes |
| **GetStaticTypeHash()** | yes | no (use `GetStaticTypeMeta().typeHash`) |
| **GetTypeMeta() instance** | no | yes (virtual, correct through a base pointer) |
| **Is\<T\>() / Cast\<T\>()** | no | yes |
| **Serialize / Deserialize** | yes (non-virtual) | yes (virtual) |
| **ForEachFieldStatic** | const only | mutable and const |
| **BE_REFLECT_FIELD** | yes | yes |
| **BE_FUNCTION**, `AcceptPropertyVisitor` | no | yes |
| **Use case** | Events | Classes / polymorphic types |

## When to Use

**Use `BE_EVENT` when:**
- The type is known statically (no polymorphism).
- The event data is immutable.
- You need reflection for serialization or logging.

**Use `BE_CLASS` when:**
- You need `Is<T>()` / `Cast<T>()`, polymorphic inheritance with a factory, mutable field iteration or method reflection.

## Usage Pattern

```cpp
struct MyEvent {
    BE_EVENT(MyEvent)
    BE_REFLECT_FIELD int32_t playerId = 0;
    BE_REFLECT_FIELD float value = 0.0f;
};
```

## Generated API

| Method | Description |
|--------|-------------|
| `GetStaticTypeMeta()` | `ClassMeta&` |
| `GetStaticTypeHash()` | `uint64_t` type hash |
| `GetStaticTypeName()` | `StringView` |
| `GetStaticFieldCount()` | Number of reflected fields |
| `ForEachFieldStatic(obj, func)` | Constexpr iteration over fields (const only) |
| `Serialize(ISerializer&) const` / `Deserialize(IDeserializer&)` | Write / read the reflected fields |

## Combining with EventBase

`BE_EVENT` does not make a type dispatchable; `Emit` / `Enqueue` / subscriptions come from `EventBase<T>`. The two compose:

```cpp
struct FastEvent : EventBase<FastEvent> { int value = 0; FastEvent() = default; explicit FastEvent(int v) : value(v) {} };  // dispatch only
struct SceneFixedUpdateEvent : EventBase<SceneFixedUpdateEvent> { BE_EVENT(SceneFixedUpdateEvent) BE_REFLECT_FIELD float deltaTime = 0.0f; /* ctors omitted */ };   // dispatch + reflection (Events/SceneEvents.h)
struct DebugData { BE_EVENT(DebugData) BE_REFLECT_FIELD int value = 0; }; // data only, cannot be Emit()ted
```

`EventBase<T>` derives from `BaseEvent`, which has a virtual destructor, so an event that derives from it carries a vptr regardless of `BE_EVENT`. The zero-overhead numbers apply to a standalone `BE_EVENT` struct (`sizeof` of an empty one is 1, one with an `int32_t` and a `float` is 8; see `tests/BECore/ReflectionEventTest.cpp`).

Choose:
- **EventBase only** for hot-path events that need no introspection.
- **EventBase + BE_EVENT** when the event is also logged, serialized or inspected.
- **BE_EVENT only** for plain reflected data that is never dispatched.

## By name

A subscriber or a caller that has the event's name only (the control API, a script) reaches the global channel through `Events/EventsByName.h` (`EventSubscriptions`, `EmitByName`, `EnqueueByName`; contract and statuses: `src/Modules/Events/CLAUDE.md`, "By name"). It needs `BE_EVENT` **and** `EventBase<T>`: that pair fills `TypeInfo::events`. A data-only `BE_EVENT` is `not_dispatchable`; one with no default constructor can be subscribed to but is `not_emittable`. The header of the event must be in a folder of `CI/meta_generator/reflection_targets.json` and its `.gen.hpp` included by a `.cpp`, or the event is never registered. A client of the control API may emit it only when it declares `static constexpr bool kClientEmittable = true;` (see "Events of an object" for a member's payload): give it only to an event whose every member is a reflected field (no pointer, no view).

## Events of an object

A class that has events of its own (a button's click) declares each as a member, on the same line as the marker, in a `BE_CLASS`:

```cpp
struct Clicked { BE_EVENT(Clicked) BE_REFLECT_FIELD int32_t button = 0; };   // the payload: a BE_EVENT or a BE_CLASS, no EventBase
struct Button { BE_CLASS(Button)
    BE_EVENT_FIELD ObjectEvent<Clicked> _clicked;   // by name "clicked"; the member is no serialized field
};
// _clicked.Emit(Clicked{.button = 1});  or by name: EventSubscriptions::Subscribe(ref, "clicked", handler)
```

`ObjectEvent.h` (`BECore/Reflection`): the member owns its listeners, so an object that dies drops them and a subscription that dies first leaves the object; the object may even die in a handler. The payload must be complete and reflected (a `static_assert` names `BE_EVENT_FIELD` otherwise); a payload with no default constructor can be subscribed to, not emitted by name (`not_emittable`). Not allowed in a `BE_EVENT`. Each member costs one channel (about 40 bytes) and a copy of the object starts with none of the original's listeners. By name: `src/Modules/Events/CLAUDE.md`, "By name".

**From a client of the control API** (`subscribe_event`, `emit_event`: `src/Modules/BECore/Control/CLAUDE.md`): the object is a root and the member the last segment of `path`, the segments before it objects held **by value** (a pointer, a list or an optional is not followed: give that object a root of its own). A client can subscribe to any member; it can emit one only when the **payload** opts in, in the payload struct (a `BE_EVENT` or a `BE_CLASS`, no `EventBase` needed), and every member of that payload is a reflected field (no pointer, no view, no state the reflection does not see) with a default constructor:

```cpp
struct Clicked { BE_EVENT(Clicked) static constexpr bool kClientEmittable = true; BE_REFLECT_FIELD int32_t button = 0; };
// {"method":"subscribe_event","params":{"root":"ui","path":"play.clicked"}}  -> pushes {"event":"object_event","data":{"data":{"button":1},"event":"clicked","path":"play","root":"ui"}}
// {"method":"emit_event","params":{"root":"ui","path":"play.clicked","fields":{"button":1}}}  -> the same payload reaches the button's listeners
```

A payload that did not opt in is `not_emittable` before its `fields` are read. `describe_type(name, fields=["allEvents"])` lists the members of a type with `emit`.

## Best Practices

### DO
- Use `BE_EVENT` for event-like types that need reflection.
- Mark fields with `BE_REFLECT_FIELD`.
- Keep events immutable and use `constexpr` constructors where possible.
- Use `GetStaticTypeHash()` as a stable per-type key when you need one.

### DON'T
- Use it for polymorphic types (use `BE_CLASS`).
- Modify event fields after construction.
- Expect `Is<T>()` / `Cast<T>()` (not available).
- Use `BE_FUNCTION` or `BE_EVENT_FIELD` in a `BE_EVENT` (an event has no reflected methods or event members).
