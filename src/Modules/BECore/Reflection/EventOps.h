#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Utils/PassKey.h>
#include <Events/EventChannel.h>
#include <type_traits>

namespace BECore {

    /// An event type that derives `EventBase<T>` (the base names the event as `EventType`), so its channel can be reached
    template <typename T>
    concept DispatchableEvent = requires {
        typename T::EventType;
    }
    &&std::is_same_v<typename T::EventType, T>;

    /**
     * @brief A type that declares `static constexpr bool kClientEmittable = true;`: a client of the control API may make it from fields
     *
     * One reading of the flag for an event (`EventOps::clientEmit`) and for the payload of an event member (`EventFieldDesc::clientEmit`),
     * so the two cannot differ. A type with the flag `false`, or without it, does not satisfy it.
     */
    template <typename T>
    concept ClientEmittable = requires {
        requires T::kClientEmittable;
    };

    namespace Detail {

        /// The step every by-name read of an event ends with, whatever type it loaded: closes the load and says whether the reader holds no error
        inline bool FinishEventLoad(IDeserializer& fields) {
            fields.FinishLoad();
            return !fields.HasErrors();
        }

    }  // namespace Detail

    /**
     * @brief How to reach the channel and the queue of one event type without naming it: `TypeInfo::events`
     *
     * Plain function pointers and no `EventBase.h` or `MoveOnlyFunction`: this header is included by every reflected type, and the
     * latter's header includes the assert macros, which emit events. Null for a type that is not an `EventBase<T>`.
     */
    struct EventOps {
        /// Adds (instance, invoker) to the channel of the type, as a subscription of a `SubscriptionHolder` does
        EventConnection (*connect)(void* instance, EventInvoker invoker) = nullptr;
        /// Makes an event of the type and loads it from @p fields, then delivers it at once (`Emit`) or queues it (`Enqueue`).
        /// Returns whether it did: nothing is delivered when @p fields holds an error after the load, so the caller makes the reader
        /// strict first. Null for a type that cannot be made by default and copied.
        bool (*emitFrom)(IDeserializer& fields) = nullptr;
        bool (*enqueueFrom)(IDeserializer& fields) = nullptr;
        /// True for an event that declares `static constexpr bool kClientEmittable = true;`. An event may hold state the reflection does
        /// not see (a pointer, a view), so what a client makes from fields (the control API) is limited to the events that opted in:
        /// every member of such an event is a reflected field. Code that emits by name is not limited by it.
        bool clientEmit = false;

        /// @tparam kLoadsFields whether the type has a `Deserialize` (the generator never defines one for a fieldless `BE_EVENT`)
        template <DispatchableEvent T, bool kLoadsFields>
        static const EventOps& Of() {
            static constexpr EventOps kOps = MakeOps<T, kLoadsFields>();
            return kOps;
        }

    private:
        template <typename T, bool kLoadsFields>
        static constexpr EventOps MakeOps() {
            EventOps ops;
            ops.connect = &Connect<T>;
            if constexpr (ClientEmittable<T>) {
                ops.clientEmit = true;
            }
            if constexpr (std::is_default_constructible_v<T> && std::is_copy_constructible_v<T>) {
                ops.emitFrom = &EmitFrom<T, kLoadsFields>;
                ops.enqueueFrom = &EnqueueFrom<T, kLoadsFields>;
            }
            return ops;
        }

        template <typename T>
        static EventConnection Connect(void* instance, EventInvoker invoker) {
            return T::ConnectErased(instance, invoker, PassKey<EventOps>{});
        }

        template <typename T, bool kLoadsFields>
        static bool Load(T& event, IDeserializer& fields) {
            if constexpr (kLoadsFields) {
                event.Deserialize(fields);
            }
            return Detail::FinishEventLoad(fields);
        }

        template <typename T, bool kLoadsFields>
        static bool EmitFrom(IDeserializer& fields) {
            T event{};
            if (!Load<T, kLoadsFields>(event, fields)) {
                return false;
            }
            T::Emit(event);
            return true;
        }

        template <typename T, bool kLoadsFields>
        static bool EnqueueFrom(IDeserializer& fields) {
            T event{};
            if (!Load<T, kLoadsFields>(event, fields)) {
                return false;
            }
            T::Enqueue(event);
            return true;
        }
    };

}  // namespace BECore
