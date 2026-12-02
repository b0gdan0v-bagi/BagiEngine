#include "EventsByName.h"

#include <BECore/Control/ReflectionControl.h>
#include <BECore/Reflection/MethodCall.h>

namespace BECore {

    namespace {

        constexpr StringView kUnknownKeyPrefix = "Unknown key ";
        constexpr size_t kMaxQuotedErrors = 3;

        std::unexpected<EventByNameError> Fail(EventByNameStatus status, String message) {
            return std::unexpected(EventByNameError{status, std::move(message)});
        }

        /// The event of that name, or the reason there is none to subscribe to
        std::expected<const TypeInfo*, EventByNameError> FindDispatchable(StringView name, const TypeRegistry& registry) {
            const TypeInfo* info = registry.Find(name);
            if (info == nullptr) {
                return Fail(EventByNameStatus::unknown_event, Format("There is no event '{}'", ShownName(name)));
            }
            if (info->events == nullptr) {
                return Fail(EventByNameStatus::not_dispatchable, Format("'{}' is not an event that can be reached by name", info->Name()));
            }
            return info;
        }

        /// `Moved: field 'count': Invalid integer value 'many'`, the first errors one after the other; an unknown key reads `Unknown field 'x'`
        String FieldsMessage(StringView event, const IDeserializer& fields) {
            const Vector<DeserializeError>& errors = fields.GetErrors();
            String text = String(event.data(), event.size());
            text += ':';
            for (size_t i = 0; i < errors.size() && i < kMaxQuotedErrors; ++i) {
                const StringView path = errors[i].path;
                const StringView message = errors[i].errorMessage;
                text += i == 0 ? " " : "; ";
                if (message.starts_with(kUnknownKeyPrefix)) {
                    text += Format("Unknown field {}", message.substr(kUnknownKeyPrefix.size()));
                } else if (path.empty()) {
                    text.append(message.data(), message.size());
                } else {
                    text += Format("field '{}': {}", path, message);
                }
            }
            if (errors.size() > kMaxQuotedErrors) {
                text += Format(" (and {} more)", errors.size() - kMaxQuotedErrors);
            }
            return text;
        }

        std::expected<void, EventByNameError> Dispatch(StringView name, IDeserializer& fields, EmitOptions options, const TypeRegistry& registry, bool enqueue) {
            const auto found = FindDispatchable(name, registry);
            if (!found) {
                return std::unexpected(found.error());
            }
            const TypeInfo& info = **found;
            const EventOps& ops = *info.events;
            if (ops.emitFrom == nullptr) {
                return Fail(EventByNameStatus::not_emittable, Format("Event '{}' cannot be made from fields: it has no default constructor", info.Name()));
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
                return Fail(EventByNameStatus::bad_fields, FieldsMessage(info.Name(), fields));
            }
            return {};
        }

    }  // namespace

    /// One subscription. The channel calls `Invoke` with the address of the node as its instance, so (instance, invoker) is unique per subscription.
    struct EventSubscriptions::Node {
        const TypeInfo* type = nullptr;
        Handler handler;
        EventConnection connection;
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
        const auto found = FindDispatchable(name, registry);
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

    void EventSubscriptions::UnsubscribeAll() {
        // A handler may drop its own holder, or this holder may be destroyed inside it: a node that runs outlives the holder and goes when its last call returns
        for (UniquePtr<Node>& node : _nodes) {
            node->connection.Reset();
            if (node->running > 0) {
                node->orphaned = true;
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

    std::expected<void, EventByNameError> EnqueueByName(StringView name, IDeserializer& fields, EmitOptions options, const TypeRegistry& registry) {
        return Dispatch(name, fields, options, registry, /*enqueue=*/true);
    }

}  // namespace BECore
