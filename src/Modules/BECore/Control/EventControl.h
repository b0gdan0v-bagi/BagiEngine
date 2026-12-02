#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers `subscribe_event`, `unsubscribe_event` and `emit_event`: the global events of the engine, reached by the name of their type
     *
     * Called by `RegisterReflectionControl`, so every service has them. `event` is the name of a type that derives `EventBase` (`TypeInfo::events`).
     *
     * - `subscribe_event` / `unsubscribe_event` answer `{event, subscribed, subscribers}`: `event` is the registry's name of the type, `subscribers` how many
     *   clients hold the subscription now. Both are idempotent. Refused with `unknown_event`, `not_dispatchable` (the codes of `EventByNameStatus`) or `invalid_params`.
     * - A delivered event of a subscribed name is pushed as `{"event": <type name>, "data": <its reflected fields>}` (`{}` for none), in the order of the
     *   fields. The transport broadcasts: every connected client gets the push, subscribed or not (no per-client push exists, as for `log` and `state_changed`).
     *   An event delivered on another thread than the one that registered the methods is not pushed: the service belongs to that thread.
     * - `emit_event {event, fields?, root?}` answers `{event}` after it delivered the event, made from `fields` (an object; none is an event with every field at its default)
     *   by `EmitByName`, so its codes apply: `not_emittable`, `bad_fields` (the message names the field), `interning`, `unknown_event` and `not_dispatchable`. **Only an event that declares
     *   `static constexpr bool kClientEmittable = true;` may be emitted by a client**: an event can hold what the reflection does not see (a pointer, a view), which
     *   fields cannot make. That is checked before `fields` is read. `root` is a named object of `ControlRoots`, never read for its object: its `allowInterning`
     *   decides whether an event with a `PoolString` may be read (`unknown_root` for no such root).
     * - There is one subscription per name, shared by the clients that asked for it, so two clients make one push per event, not two. The subscription of a
     *   connection client ends at the end of the frame in which it is no longer connected; one of a local client and of a call with no client never does.
     *
     * Registering again replaces the subscriptions: the old ones end. A request is client data: the name of an event is looked up, never interned.
     */
    void RegisterEventControl(ControlService& service);

}  // namespace BECore
