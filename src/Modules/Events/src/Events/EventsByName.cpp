#include "EventsByName.h"

#include <BECore/Control/ReflectionControl.h>
#include <BECore/Reflection/MethodCall.h>

namespace BECore {

    namespace {

        constexpr StringView kFieldNoun = "field";

        std::unexpected<EventByNameError> Fail(EventByNameStatus status, String message) {
            return std::unexpected(EventByNameError{status, std::move(message)});
        }

        std::expected<void, EventByNameError> Dispatch(StringView name, IDeserializer& fields, EmitOptions options, const TypeRegistry& registry, bool enqueue) {
            const auto found = FindEventType(name, registry);
            if (!found) {
                return std::unexpected(found.error());
            }
            const TypeInfo& info = **found;
            const EventOps& ops = *info.events;
            if (ops.emitFrom == nullptr) {
                return Fail(EventByNameStatus::not_emittable, Format("Event '{}' cannot be made from fields: it has no default or copy constructor", info.Name()));
            }
            if (!options.allowInterning && TypeInterns(info, registry)) {
                return Fail(EventByNameStatus::interning, Format("Event '{}' has a PoolString field: reading it would grow the pool of texts", info.Name()));
            }

            bool delivered = false;
            {
                const StrictReading strict(fields);
                delivered = enqueue ? ops.enqueueFrom(fields) : ops.emitFrom(fields);
            }
            if (!delivered) {
                return Fail(EventByNameStatus::bad_fields, ArgumentMessage(info.Name(), kFieldNoun, fields));
            }
            return {};
        }

        /// The member of an object's type (or an ancestor's) that a name asks for, with its payload type: what both object overloads check first
        struct ObjectEventTarget {
            const EventFieldDesc* event = nullptr;
            const TypeInfo* payload = nullptr;
            ObjectEventChannel* channel = nullptr;
        };

        std::expected<ObjectEventTarget, EventByNameError> FindObjectEvent(TypedRef object, StringView name, const TypeRegistry& registry) {
            if (!object) {
                return Fail(EventByNameStatus::no_object, Format("Cannot reach event '{}': there is no object", ShownName(name)));
            }
            if (object.isConst) {
                return Fail(EventByNameStatus::const_object, Format("Event '{}' of '{}' changes the object, and the object is const", ShownName(name), object.type->Name()));
            }
            const EventFieldRef found = registry.FindEvent(*object.type, name);
            if (!found) {
                return Fail(EventByNameStatus::unknown_event, Format("Type '{}' has no event '{}'", object.type->Name(), ShownName(name)));
            }
            const TypeInfo* payload = registry.Find(found.event->payload);
            if (payload == nullptr) {
                return Fail(EventByNameStatus::unknown_event, Format("The payload of event '{}' of '{}' is not a registered type", found.event->name, found.owner->Name()));
            }
            // The owner's subobject: the offsets of the chain are the registry's rule
            return ObjectEventTarget{found.event, payload, found.event->channel(static_cast<char*>(object.Address()) + found.offset)};
        }

    }  // namespace

    std::expected<const TypeInfo*, EventByNameError> FindEventType(StringView name, const TypeRegistry& registry) {
        const TypeInfo* info = registry.Find(name);
        if (info == nullptr) {
            return Fail(EventByNameStatus::unknown_event, Format("There is no event '{}'", ShownName(name)));
        }
        if (info->events == nullptr) {
            return Fail(EventByNameStatus::not_dispatchable, Format("'{}' is not an event that can be reached by name", info->Name()));
        }
        return info;
    }

    /// One subscription. The channel calls `Invoke` with the address of the node as its instance, so (instance, invoker) is unique per subscription.
    struct EventSubscriptions::Node {
        const TypeInfo* type = nullptr;
        Handler handler;
        /// Exactly one of the two is bound: a global event's connection, or the link to the member of an object
        EventConnection connection;
        ObjectEventLink link;
        /// Made by the overload that takes an object: `link` is the one to look at
        bool ofObject = false;
        /// How many calls of the handler are on the stack (a handler may emit its own event)
        uint32_t running = 0;
        /// Dropped by its holder while it ran: the last call to return destroys it
        bool orphaned = false;
    };

    EventSubscriptions::EventSubscriptions() = default;

    EventSubscriptions::~EventSubscriptions() {
        UnsubscribeAll();
    }

    std::expected<void, EventByNameError> EventSubscriptions::Subscribe(StringView name, Handler handler, const TypeRegistry& registry) {
        const auto found = FindEventType(name, registry);
        if (!found) {
            return std::unexpected(found.error());
        }
        UniquePtr<Node> node = MakeUnique<Node>();
        node->type = *found;
        node->handler = std::move(handler);
        node->connection = node->type->events->connect(node.get(), &Invoke);
        _nodes.push_back(std::move(node));
        return {};
    }

    std::expected<void, EventByNameError> EventSubscriptions::Subscribe(TypedRef object, StringView event, Handler handler, const TypeRegistry& registry) {
        const auto target = FindObjectEvent(object, event, registry);
        if (!target) {
            return std::unexpected(target.error());
        }
        UniquePtr<Node> node = MakeUnique<Node>();
        node->type = target->payload;
        node->ofObject = true;
        node->handler = std::move(handler);
        target->channel->Connect(node->link, node.get(), &Invoke);
        _nodes.push_back(std::move(node));
        return {};
    }

    size_t EventSubscriptions::LiveCount() const {
        size_t live = 0;
        for (const UniquePtr<Node>& node : _nodes) {
            live += (!node->ofObject || node->link.IsBound()) ? 1 : 0;
        }
        return live;
    }

    void EventSubscriptions::UnsubscribeAll() {
        // A handler may drop its own holder, or this holder may be destroyed inside it: a node that runs outlives the holder and goes when its last call returns
        for (UniquePtr<Node>& node : _nodes) {
            node->connection.Reset();
            node->link.Reset();
            if (node->running > 0) {
                node->orphaned = true;
                // Not a leak: the last `Invoke` that returns destroys the node (the handler on the stack still uses it)
                static_cast<void>(node.release());
            }
        }
        _nodes.clear();
    }

    void EventSubscriptions::Invoke(void* instance, const void* event) {
        auto* node = static_cast<Node*>(instance);
        ++node->running;
        node->handler(EventView(*node->type, event));
        if (--node->running == 0 && node->orphaned) {
            const UniquePtr<Node> last(node);
        }
    }

    std::expected<void, EventByNameError> EmitByName(StringView name, IDeserializer& fields, EmitOptions options, const TypeRegistry& registry) {
        return Dispatch(name, fields, options, registry, /*enqueue=*/false);
    }

    std::expected<void, EventByNameError> EmitByName(TypedRef object, StringView event, IDeserializer& fields, EmitOptions options, const TypeRegistry& registry) {
        const auto target = FindObjectEvent(object, event, registry);
        if (!target) {
            return std::unexpected(target.error());
        }
        const EventFieldDesc& desc = *target->event;
        if (desc.emitFrom == nullptr) {
            return Fail(EventByNameStatus::not_emittable, Format("Event '{}' cannot be made from fields: its payload has no default constructor", desc.name));
        }
        if (!options.allowInterning && TypeInterns(*target->payload, registry)) {
            return Fail(EventByNameStatus::interning, Format("Event '{}' has a PoolString field: reading it would grow the pool of texts", desc.name));
        }

        bool delivered = false;
        {
            const StrictReading strict(fields);
            // A handler may destroy the object: nothing of it is read after this call
            delivered = desc.emitFrom(*target->channel, *target->payload, fields);
        }
        if (!delivered) {
            return Fail(EventByNameStatus::bad_fields, ArgumentMessage(desc.name, kFieldNoun, fields));
        }
        return {};
    }

    std::expected<void, EventByNameError> EnqueueByName(StringView name, IDeserializer& fields, EmitOptions options, const TypeRegistry& registry) {
        return Dispatch(name, fields, options, registry, /*enqueue=*/true);
    }

}  // namespace BECore
