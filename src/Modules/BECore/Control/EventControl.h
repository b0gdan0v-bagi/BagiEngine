#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers `subscribe_event` and `unsubscribe_event`: the global events of the engine, reached by the name of their type
     *
     * Called by `RegisterReflectionControl`, so every service has them. `event` is the name of a type that derives `EventBase` (`TypeInfo::events`).
     *
     * - `subscribe_event` / `unsubscribe_event` answer `{event, subscribed, subscribers}`: `event` is the registry's name of the type, `subscribers` how many
     *   clients hold the subscription now. Both are idempotent. Refused with `unknown_event`, `not_dispatchable` (the codes of `EventByNameStatus`) or `invalid_params`.
     * - A delivered event of a subscribed name is pushed as `{"event": <type name>, "data": <its reflected fields>}` (`{}` for none), in the order of the
     *   fields. The transport broadcasts: every connected client gets the push, subscribed or not (no per-client push exists, as for `log` and `state_changed`).
     *   An event delivered on another thread than the one that registered the methods is not pushed: the service belongs to that thread.
     * - There is one subscription per name, shared by the clients that asked for it, so two clients make one push per event, not two. The subscription of a
     *   connection client ends at the end of the frame in which it is no longer connected; one of a local client and of a call with no client never does.
     *
     * Registering again replaces the subscriptions: the old ones end. A request is client data: the name of an event is looked up, never interned.
     */
    void RegisterEventControl(ControlService& service);

}  // namespace BECore
