#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Why an event was not subscribed to, emitted or queued by name; none of them changes anything. `no_object` and `const_object` are
    /// those of an event of an object: an empty reference, and a reference that promises the object is only read
    CORE_ENUM(EventByNameStatus, uint8_t, unknown_event, not_dispatchable, not_emittable, bad_fields, interning, no_object, const_object)

    /// A refused subscribe, emit or enqueue: the status and a message that names the event and, for bad fields, the field and the reason
    struct EventByNameError {
        EventByNameStatus status = EventByNameStatus::unknown_event;
        String message;
    };

    struct EmitOptions {
        /// Reading the fields of an event that holds a `PoolString` interns the text of the client; refused unless the caller allows it (as `allowInterning` of a control root)
        bool allowInterning = false;
    };

    /// The type of the event named @p name, as `EventSubscriptions::Subscribe` and `EmitByName` find it: `unknown_event` for no such type, `not_dispatchable` for a
    /// type that is no `EventBase`. The name is client text: looked up, never interned. For a caller that needs the registry's own name of the event
    [[nodiscard]] std::expected<const TypeInfo*, EventByNameError> FindEventType(StringView name, const TypeRegistry& registry = TypeRegistry::GetInstance());

    /// One delivered event as a handler sees it: the type and the address of the event, valid only during the call
    class EventView {
    public:
        EventView(const TypeInfo& type, const void* event) : _type(&type), _event(event) {}

        [[nodiscard]] const TypeInfo& Type() const {
            return *_type;
        }

        /// The event itself, an object of `Type()`, for a reader that holds the offsets of its fields; valid only during the call
        [[nodiscard]] const void* Address() const {
            return _event;
        }

        /// Writes the reflected fields of the event under their names; nothing for an event with none
        void Save(ISerializer& serializer) const {
            if (_type->serialize != nullptr) {
                _type->serialize(_event, serializer);
            }
        }

        /// The event as a @p T (an `EventBase<T>` with `BE_EVENT`), or null when it is another type
        template <typename T>
        [[nodiscard]] const T* As() const {
            return T::GetStaticTypeMeta().typeHash == _type->Hash() ? static_cast<const T*>(_event) : nullptr;
        }

    private:
        const TypeInfo* _type;
        const void* _event;
    };

    /**
     * @brief The subscriptions to events that were made by the name of the event, global or of an object; they end in the destructor
     *
     * The by-name twin of `SubscriptionHolder`, for a caller that has no event type at compile time (a script, the control API). The
     * handler is called with the order and the reentrancy rules of the channel (`Events/CLAUDE.md`): a handler may call `Subscribe`,
     * `UnsubscribeAll` or destroy this object, and the handler that is running is destroyed after it returns. A subscription to an
     * object's event ends also when the object dies (even inside one of its handlers; the holder then has nothing to reset),
     * and the holder never owns the object. One thread only.
     * Not copied or moved: a subscription is bound to the address of its node.
     */
    class EventSubscriptions {
    public:
        using Handler = MoveOnlyFunction<void(const EventView&)>;

        EventSubscriptions();
        ~EventSubscriptions();

        EventSubscriptions(const EventSubscriptions&) = delete;
        EventSubscriptions& operator=(const EventSubscriptions&) = delete;
        EventSubscriptions(EventSubscriptions&&) = delete;
        EventSubscriptions& operator=(EventSubscriptions&&) = delete;

        /// Calls @p handler on every `Emit` of the event type named @p name. `unknown_event` for no such type, `not_dispatchable` for a
        /// type that is no `EventBase`. One subscription is one allocation, a delivery none. The name is client text: it is looked up, never interned.
        [[nodiscard]] std::expected<void, EventByNameError> Subscribe(StringView name, Handler handler, const TypeRegistry& registry = TypeRegistry::GetInstance());

        /**
         * @brief Calls @p handler on every `Emit` of the event member @p event of @p object (`BE_EVENT_FIELD`), found in its type and its ancestors
         *
         * The handler gets the same `EventView` as for a global event, of the member's payload type. `no_object` for an empty @p object,
         * `const_object` for a const one (a subscription changes the object's listeners), `unknown_event` for no such member and for a
         * payload type that is not registered. One subscription is one allocation, a delivery none. @p event is client text: looked up, never interned.
         * The reference is not kept: the subscription follows the object's member, not the `TypedRef`.
         */
        [[nodiscard]] std::expected<void, EventByNameError> Subscribe(TypedRef object, StringView event, Handler handler, const TypeRegistry& registry = TypeRegistry::GetInstance());

        /// Ends every subscription now; a handler that is running finishes first
        void UnsubscribeAll();

        [[nodiscard]] size_t Count() const {
            return _nodes.size();
        }

        /// The subscriptions that can still be called: every one of a global event, and one of an object's event while that object lives
        /// (`Count()` also holds the ones whose object died, which nothing calls and `UnsubscribeAll` ends)
        [[nodiscard]] size_t LiveCount() const;

    private:
        struct Node;

        static void Invoke(void* instance, const void* event);

        Vector<UniquePtr<Node>> _nodes;
    };

    /**
     * @brief Makes the event @p name from @p fields and delivers it at once to every subscriber, by name or not
     *
     * @p fields is read at its current scope (the reflected fields of the event under their names) and made strict for the call (a wrong
     * type, a missing value and an unknown key are errors) and put back afterwards. Nothing is delivered and nothing changes when
     * the event is refused: `unknown_event`, `not_dispatchable` (no `EventBase`), `not_emittable` (no default or copy constructor),
     * `interning` (a field holds a `PoolString` and @p options does not allow it; decided before the first read), `bad_fields` (the
     * errors stay in @p fields for the caller). The name is client text, never interned. Not for an event that threads share without their own lock.
     */
    [[nodiscard]] std::expected<void, EventByNameError> EmitByName(StringView name, IDeserializer& fields, EmitOptions options = {}, const TypeRegistry& registry = TypeRegistry::GetInstance());

    /**
     * @brief Makes the payload of the event member @p event of @p object from @p fields and delivers it at once to the listeners of that member
     *
     * Reaches the by-name subscribers of that member (`EventSubscriptions::Subscribe(TypedRef, ...)`) and the raw listeners of its channel
     * alike. Reads @p fields as the global overload does (strict for the call, the errors stay in it). Nothing is delivered and nothing
     * changes when it is refused: `no_object`, `const_object` (emitting runs code of the object), `unknown_event` (no such member, or its
     * payload type is not registered), `not_emittable` (the payload has no default constructor), `interning` (a field of the payload
     * holds a `PoolString` and @p options does not allow it), `bad_fields`. A handler may destroy @p object: it is not touched after the delivery.
     * @p event is client text, never interned. There is no queued form: an object has no queue of its own.
     */
    [[nodiscard]] std::expected<void, EventByNameError> EmitByName(TypedRef object, StringView event, IDeserializer& fields, EmitOptions options = {},
                                                                   const TypeRegistry& registry = TypeRegistry::GetInstance());

    /// As `EmitByName`, but the event waits in the queue of its type until its `Update()`
    [[nodiscard]] std::expected<void, EventByNameError> EnqueueByName(StringView name, IDeserializer& fields, EmitOptions options = {}, const TypeRegistry& registry = TypeRegistry::GetInstance());

}  // namespace BECore
