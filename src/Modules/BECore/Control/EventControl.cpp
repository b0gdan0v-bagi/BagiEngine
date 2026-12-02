#include "EventControl.h"

#include <BECore/Control/ControlBuiltinAnswers.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <Events/EventsByName.h>

namespace BECore {

    namespace {

        constexpr StringView kFrameEndHook = "event_control";

        /// The wire code of a refused subscription: the name of the status
        ControlError FromEventError(const EventByNameError& error) {
            return MakeControlError(EnumUtils<EventByNameStatus>::ToString(error.status), error.message);
        }

        /// The clients that hold one event name and the one subscription they share
        struct EventEntry {
            EventSubscriptions subscriptions;
            Vector<IntrusivePtr<ControlClient>> clients;  // a null one is the engine's own call
        };

        /// What the methods and the frame end hook share; it dies with the last of them, that is with the service
        class EventControlState final : public RefCountedNonAtomic {
        public:
            HashMap<String, UniquePtr<EventEntry>> entries;  // by the registry's name of the type

            /// Ends the subscriptions of the connection clients that are gone, and the entries nobody holds any more
            void DropGoneClients() {
                for (auto it = entries.begin(); it != entries.end();) {
                    Vector<IntrusivePtr<ControlClient>>& clients = it->second->clients;
                    eastl::erase_if(clients, [](const IntrusivePtr<ControlClient>& client) { return client != nullptr && !client->IsLocal() && !client->IsConnected(); });
                    if (clients.empty()) {
                        it = entries.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
        };

        /// The type that the `event` of a request names
        std::expected<const TypeInfo*, ControlError> ReadEventType(ControlCall& call) {
            const auto name = RequireParamString(call.Params(), "event");
            if (!name) {
                return std::unexpected(name.error());
            }
            const auto type = FindEventType(*name);
            if (!type) {
                return std::unexpected(FromEventError(type.error()));
            }
            return *type;
        }

        void ReplySubscription(ControlCall& call, const TypeInfo& type, bool subscribed, size_t subscribers) {
            EventSubscriptionAnswer answer;
            answer.event = TextView(type.Name());
            answer.subscribed = subscribed;
            answer.subscribers = static_cast<uint32_t>(subscribers);
            call.ReplyObject(answer);
        }

        void HandleSubscribe(ControlCall& call, ControlService& service, EventControlState& state, Thread::Id owner) {
            const auto type = ReadEventType(call);
            if (!type) {
                call.Fail(type.error());
                return;
            }
            const String key((*type)->Name());
            auto found = state.entries.find(key);
            if (found == state.entries.end()) {
                UniquePtr<EventEntry> entry = MakeUnique<EventEntry>();
                // The service belongs to the thread that registered the methods: an event emitted elsewhere is not pushed
                const auto subscribed = entry->subscriptions.Subscribe(key, [&service, owner](const EventView& event) {
                    if (Thread::CurrentId() != owner) {
                        return;
                    }
                    service.Publish(event.Type().Name(), [&event](JsonWriter& data) {
                        JsonStreamSerializer fields(data);
                        event.Save(fields);
                        fields.Finish();
                    });
                });
                if (!subscribed) {
                    call.Fail(FromEventError(subscribed.error()));
                    return;
                }
                found = state.entries.emplace(key, std::move(entry)).first;
            }
            Vector<IntrusivePtr<ControlClient>>& clients = found->second->clients;
            const IntrusivePtr<ControlClient> asker(call.GetClient());
            if (eastl::find(clients.begin(), clients.end(), asker) == clients.end()) {
                clients.push_back(asker);
            }
            ReplySubscription(call, **type, true, clients.size());
        }

        void HandleUnsubscribe(ControlCall& call, EventControlState& state) {
            const auto type = ReadEventType(call);
            if (!type) {
                call.Fail(type.error());
                return;
            }
            const auto found = state.entries.find(String((*type)->Name()));
            if (found == state.entries.end()) {
                ReplySubscription(call, **type, false, 0);
                return;
            }
            Vector<IntrusivePtr<ControlClient>>& clients = found->second->clients;
            const IntrusivePtr<ControlClient> asker(call.GetClient());
            clients.erase(eastl::remove(clients.begin(), clients.end(), asker), clients.end());
            const size_t remaining = clients.size();
            if (remaining == 0) {
                state.entries.erase(found);
            }
            ReplySubscription(call, **type, false, remaining);
        }

    }  // namespace

    void RegisterEventControl(ControlService& service) {
        const IntrusivePtr<EventControlState> state = New<EventControlState>();
        const Thread::Id owner = Thread::CurrentId();
        service.RegisterHandler("subscribe_event", [&service, state, owner](ControlCall& call) { HandleSubscribe(call, service, *state, owner); });
        service.RegisterHandler("unsubscribe_event", [state](ControlCall& call) { HandleUnsubscribe(call, *state); });
        service.SetFrameEndHook(kFrameEndHook, [state] { state->DropGoneClients(); });

        const ControlParamInfo event{"event", "string", true, "The name of an event type"};
        service.DescribeMethod("subscribe_event", {"Pushes an event of the engine to the clients each time it is delivered, as {event, data}", {event}});
        service.DescribeMethod("unsubscribe_event", {"Ends the subscription of this client to an event", {event}});
    }

}  // namespace BECore
