#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers `subscribe_event`, `unsubscribe_event` and `emit_event`: the global events of the engine by the name of their type, and the events of an object by root and path
     *
     * Called by `RegisterReflectionControl`, so every service has them. A request names its event in one of two ways, and giving both is `invalid_params`:
     * - `event`: the name of a type that derives `EventBase` (`TypeInfo::events`), a global event.
     * - `root` and `path`: the event member of an object. The last segment of `path` is the member (a serialized name: `clicked` for `_clicked`), the segments before it name an
     *   object held **by value** under the root's object (`panel.first.clicked`; none: the root's own object). A pointer, a list, an optional or a variant is not followed (`not_found`): a game
     *   registers a root that resolves to such an object. The member is found in the object's type and its ancestors. `path` without `root` is `invalid_params`.
     *
     * - `subscribe_event` / `unsubscribe_event` answer `{event, subscribed, subscribers}` and, for an object, also `root` and `path` (the object's, normalized): `event` is the registry's name of
     *   the type or of the member, `subscribers` how many clients hold the subscription now. Both are idempotent. Refused with `unknown_event`, `not_dispatchable` (the codes of
     *   `EventByNameStatus`), `invalid_params`, for an object also `unknown_root`, `no_object`, `const_object` (a const root) and the codes of a bad `path` (`PropertyErrorCode`).
     * - A delivered event of a subscribed name is pushed as `{"event": <type name>, "data": <its reflected fields>}` (`{}` for none), in the order of the
     *   fields. One of an object is pushed as `{"event": "object_event", "data": {"root", "path", "event", "data"}}`, `data` being the payload's fields. The transport broadcasts:
     *   every connected client gets the push, subscribed or not (no per-client push exists, as for `log` and `state_changed`).
     *   An event delivered on another thread than the one that registered the methods is not pushed: the service belongs to that thread.
     * - The subscription of an object is one per `(root, path, member)` and is bound to the object the root named when it was made. A client that subscribes again after that object
     *   died, or after the root began to name another one, **rebinds** it to the object of now (the clients stay). An object that died ends its subscription silently at the end of the
     *   frame: nobody is told. `unsubscribe_event` of an object resolves no object (it works after the object is gone, and for a root that has none now): it answers `subscribed: false`.
     * - The global form, `emit_event {event, fields?, root?}`, answers `{event}` after it delivered the event, made from `fields` (an object; none is an event with every field at its default)
     *   by `EmitByName`, so its codes apply: `not_emittable`, `bad_fields` (the message names the field), `interning`, `unknown_event` and `not_dispatchable`. **Only an event that declares
     *   `static constexpr bool kClientEmittable = true;` may be emitted by a client**: an event can hold what the reflection does not see (a pointer, a view), which
     *   fields cannot make. That is checked before `fields` is read. Here `root` is a named object of `ControlRoots`, never read for its object: its `allowInterning`
     *   decides whether an event with a `PoolString` may be read (`unknown_root` for no such root).
     * - The object form, `emit_event {root, path, fields?}`, delivers the member's event through the object and answers `{event, root, path}` as a subscription does. It is refused,
     *   in this order, for the root (`unknown_root`, `no_object`, `const_object`), a bad `path`, a `readonly` or `hidden` field on the way (`read_only`, `hidden`), no such
     *   member (`unknown_event`) and a payload that does not declare `kClientEmittable` (`not_emittable`); then `fields` is read with the codes above, `root`'s `allowInterning`
     *   deciding about a `PoolString`.
     * - There is one subscription per name, shared by the clients that asked for it, so two clients make one push per event, not two. The subscription of a
     *   connection client ends at the end of the frame in which it is no longer connected; one of a local client and of a call with no client never does.
     *
     * Registering again replaces the subscriptions: the old ones end. A request is client data: the name of an event is looked up, never interned.
     */
    void RegisterEventControl(ControlService& service);

}  // namespace BECore
