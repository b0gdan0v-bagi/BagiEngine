# Events cannot be subscribed to or emitted by name at run time, and an object has no events of its own

- Version: 0.32.5
- Entry: reflection-events-by-name
- Date: 2026-12-02
- Bump: patch

## Added
- `Events/EventsByName.h`: `EventSubscriptions` subscribes to an event by its type name, `EmitByName` and `EnqueueByName` make one from the fields of an `IDeserializer`. An event needs `BE_EVENT` and `EventBase<T>`, and its header a reflected folder. Adapt: nothing.
- `BE_EVENT_FIELD ObjectEvent<Payload> _clicked;` in a `BE_CLASS`: an event of one object, subscribed to and emitted from C++ or by object and name; it is no serialized field. Adapt: nothing.
- Control API: `subscribe_event`, `unsubscribe_event` and `emit_event`, for a global event by `event` and for one of an object by `root` and `path`; a subscribed event is pushed to the clients. A client emits only a payload that declares `static constexpr bool kClientEmittable = true;`. Adapt: nothing.
- `schema` lists the events that can be reached by name, `describe_type` the events of a type (`allEvents`). Adapt: nothing.

## Changed
- The events of `SceneEvents.h` are registered in `TypeRegistry`. Adapt: nothing.
- The reflection generator has a new cache version, so the next configure writes the `.gen.hpp` files again. Adapt: run `cmake --preset <p>` after the update.
