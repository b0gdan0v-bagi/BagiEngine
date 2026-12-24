#include "EventControl.h"

#include <BECore/Control/ControlBuiltinAnswers.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/PropertyPath.h>
#include <Events/EventsByName.h>

namespace BECore {

    namespace {

        constexpr StringView kFrameEndHook = "event_control";

        /// The wire code of a refused subscription: the name of the status
        ControlError FromEventError(const EventByNameError& error) {
            return MakeControlError(EnumUtils<EventByNameStatus>::ToString(error.status), error.message);
        }

        constexpr StringView kObjectEvent = "object_event";

        /// The clients that hold one event and the one subscription they share
        struct EventEntry {
            EventSubscriptions subscriptions;
            Vector<IntrusivePtr<ControlClient>> clients;  // a null one is the engine's own call
            /// For the event of an object: the channel the subscription was bound to, compared with the one the root resolves to now and never dereferenced
            const void* channel = nullptr;
        };

        using EventEntries = HashMap<String, UniquePtr<EventEntry>>;

        /// What the methods and the frame end hook share; it dies with the last of them, that is with the service
        class EventControlState final : public RefCountedNonAtomic {
        public:
            EventEntries entries;        // a global event, by the registry's name of the type
            EventEntries objectEntries;  // an event of an object, by `ObjectAddress::Key`

            /// Ends the subscriptions of the connection clients that are gone, the entries nobody holds any more and the ones whose object died (nobody is told)
            void DropGoneClients() {
                DropGone(entries);
                DropGone(objectEntries);
            }

        private:
            static void DropGone(EventEntries& map) {
                for (auto it = map.begin(); it != map.end();) {
                    EventEntry& entry = *it->second;
                    eastl::erase_if(entry.clients, [](const IntrusivePtr<ControlClient>& client) { return client != nullptr && !client->IsLocal() && !client->IsConnected(); });
                    if (entry.clients.empty() || entry.subscriptions.LiveCount() == 0) {
                        it = map.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
        };

        /// The event member of an object that `root` and `path` of a request name: the last segment of `path` is the member, the segments before it the object under the root
        struct ObjectAddress {
            String root;
            String objectPath;  // normalized, empty for the root's own object
            String member;

            /// Unambiguous whatever bytes the texts hold: the root is length-prefixed, a member has no ':' and the path is the rest
            [[nodiscard]] String Key() const {
                return Format("{}:{}{}:{}", root.size(), root, member, objectPath);
            }
        };

        /// The object form of a request, or none when it has no `path` (the global form: `ReadEventType` then reports what is missing)
        std::expected<Optional<ObjectAddress>, ControlError> ReadObjectAddress(JsonView params) {
            const bool hasPath = FindParam(params, "path").has_value();
            if (hasPath && FindParam(params, "event")) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "give 'event' or 'path', not both"));
            }
            if (!hasPath) {
                return Optional<ObjectAddress>{};
            }
            const auto root = RequireParamString(params, "root");
            if (!root) {
                return std::unexpected(root.error());
            }
            const auto path = RequireParamString(params, "path");
            if (!path) {
                return std::unexpected(path.error());
            }
            if (path->empty()) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'path' has to end in the name of an event member"));
            }
            const auto parsed = ParsePropertyPath(*path);
            if (!parsed) {
                return std::unexpected(MakePropertyControlError(PropertyError{parsed.error().code, parsed.error().message}));
            }
            const Vector<PathSegment>& segments = parsed->segments;
            if (segments.back().kind != PathSegmentKind::Field) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "The last segment of 'path' has to be the name of an event member"));
            }
            return Optional<ObjectAddress>{ObjectAddress{String(*root), FormatPropertyPath(segments, segments.size() - 1), segments.back().text}};
        }

        /// What the event member of an ObjectAddress resolves to, for one request
        struct EventTarget {
            TypedRef object;
            EventFieldRef member;
            bool allowInterning = false;  // of the root
        };

        /**
         * @brief Resolves @p address, refusing in the order of what is read: the root, a const one (@p constReason says why the call needs a mutable
         *        object), the object, with @p refusesGuarded a `readonly` or `hidden` field on the way, then the event member
         */
        std::expected<EventTarget, ControlError> ResolveEventTarget(const ControlService& service, const ObjectAddress& address, StringView constReason, bool refusesGuarded) {
            const auto root = ResolveRoot(service, address.root);
            if (!root) {
                return std::unexpected(root.error());
            }
            if (root->object.isConst) {
                return std::unexpected(
                    MakeControlError(EnumUtils<EventByNameStatus>::ToString(EventByNameStatus::const_object), Format("The root '{}' is const, and {}", ShownClientText(address.root), constReason)));
            }
            const auto object = ResolveObject(root->object, address.objectPath);
            if (!object) {
                return std::unexpected(MakePropertyControlError(object.error()));
            }
            if (refusesGuarded && (object->readOnly || object->hidden)) {
                const PropertyErrorCode code = object->readOnly ? PropertyErrorCode::read_only : PropertyErrorCode::hidden;
                return std::unexpected(MakeControlError(EnumUtils<PropertyErrorCode>::ToString(code), Format("The path '{}' passes a {} field: its object takes no emit",
                                                                                                             ShownClientText(address.objectPath), object->readOnly ? "readonly" : "hidden")));
            }
            const EventFieldRef member = TypeRegistry::GetInstance().FindEvent(*object->object.type, address.member);
            if (!member) {
                return std::unexpected(MakeControlError(EnumUtils<EventByNameStatus>::ToString(EventByNameStatus::unknown_event),
                                                        Format("Type '{}' has no event '{}'", object->object.type->Name(), ShownClientText(address.member))));
            }
            return EventTarget{object->object, member, root->root->allowInterning};
        }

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

        void ReplySubscription(ControlCall& call, StringView event, const ObjectAddress* object, bool subscribed, size_t subscribers) {
            EventSubscriptionAnswer answer;
            answer.event = TextView(event);
            if (object != nullptr) {
                answer.path = TextView(object->objectPath);
                answer.root = TextView(object->root);
            }
            answer.subscribed = subscribed;
            answer.subscribers = static_cast<uint32_t>(subscribers);
            call.ReplyObject(answer);
        }

        void AddClient(EventEntry& entry, const IntrusivePtr<ControlClient>& asker) {
            if (eastl::find(entry.clients.begin(), entry.clients.end(), asker) == entry.clients.end()) {
                entry.clients.push_back(asker);
            }
        }

        /// Takes the asker out of the entry at @p found and the entry out of @p map when nobody is left; returns who is left
        size_t RemoveClient(EventEntries& map, EventEntries::iterator found, const IntrusivePtr<ControlClient>& asker) {
            Vector<IntrusivePtr<ControlClient>>& clients = found->second->clients;
            clients.erase(eastl::remove(clients.begin(), clients.end(), asker), clients.end());
            const size_t remaining = clients.size();
            if (remaining == 0) {
                map.erase(found);
            }
            return remaining;
        }

        void HandleSubscribeGlobal(ControlCall& call, ControlService& service, EventControlState& state, Thread::Id owner) {
            const auto type = ReadEventType(call);
            if (!type) {
                call.Fail(type.error());
                return;
            }
            const StringView name = (*type)->Name();
            auto found = state.entries.find_as(name, StringHash(), StringEqual());
            if (found == state.entries.end()) {
                UniquePtr<EventEntry> entry = MakeUnique<EventEntry>();
                // The service belongs to the thread that registered the methods: an event emitted elsewhere is not pushed
                const auto subscribed = entry->subscriptions.Subscribe(name, [&service, owner](const EventView& event) {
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
                found = state.entries.emplace(String(name), std::move(entry)).first;
            }
            AddClient(*found->second, IntrusivePtr<ControlClient>(call.GetClient()));
            ReplySubscription(call, name, nullptr, true, found->second->clients.size());
        }

        /// The push of an event of an object: `{root, path, event, data}` under the one event name `object_event`, which no type name can be
        EventSubscriptions::Handler MakeObjectPush(ControlService& service, Thread::Id owner, const ObjectAddress& address, StringView member) {
            return [&service, owner, root = address.root, path = address.objectPath, member](const EventView& event) {
                if (Thread::CurrentId() != owner) {
                    return;
                }
                service.Publish(kObjectEvent, [&](JsonWriter& data) {
                    data.BeginObject();
                    data.Key("data");
                    JsonStreamSerializer fields(data);
                    event.Save(fields);
                    fields.Finish();
                    data.Member("event", member);
                    data.Member("path", path);
                    data.Member("root", root);
                    data.EndObject();
                });
            };
        }

        void HandleSubscribeObject(ControlCall& call, ControlService& service, EventControlState& state, Thread::Id owner, const ObjectAddress& address) {
            const auto target = ResolveEventTarget(service, address, "a subscription changes the object", false);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const EventFieldRef member = target->member;
            const void* channel = member.event->channel(static_cast<char*>(target->object.Address()) + member.offset);

            const String key = address.Key();
            auto found = state.objectEntries.find(key);
            // The entry follows the member: when its object died or the root names another one now, it is made again on the object of now and keeps its clients
            if (found == state.objectEntries.end() || found->second->subscriptions.LiveCount() == 0 || found->second->channel != channel) {
                UniquePtr<EventEntry> entry = MakeUnique<EventEntry>();
                entry->channel = channel;
                const auto subscribed = entry->subscriptions.Subscribe(target->object, address.member, MakeObjectPush(service, owner, address, member.event->name));
                if (!subscribed) {
                    call.Fail(FromEventError(subscribed.error()));
                    return;
                }
                if (found == state.objectEntries.end()) {
                    found = state.objectEntries.emplace(key, std::move(entry)).first;
                } else {
                    entry->clients = std::move(found->second->clients);
                    found->second = std::move(entry);
                }
            }
            AddClient(*found->second, IntrusivePtr<ControlClient>(call.GetClient()));
            ReplySubscription(call, member.event->name, &address, true, found->second->clients.size());
        }

        void HandleSubscribe(ControlCall& call, ControlService& service, EventControlState& state, Thread::Id owner) {
            const auto address = ReadObjectAddress(call.Params());
            if (!address) {
                call.Fail(address.error());
                return;
            }
            if (*address) {
                HandleSubscribeObject(call, service, state, owner, **address);
            } else {
                HandleSubscribeGlobal(call, service, state, owner);
            }
        }

        /// Resolves no object: the entry is addressed by its text, so it can be left after the object is gone
        void HandleUnsubscribe(ControlCall& call, EventControlState& state) {
            const auto address = ReadObjectAddress(call.Params());
            if (!address) {
                call.Fail(address.error());
                return;
            }
            const IntrusivePtr<ControlClient> asker(call.GetClient());
            if (*address) {
                const ObjectAddress& object = **address;
                const auto found = state.objectEntries.find(object.Key());
                ReplySubscription(call, object.member, &object, false, found == state.objectEntries.end() ? 0 : RemoveClient(state.objectEntries, found, asker));
                return;
            }
            const auto type = ReadEventType(call);
            if (!type) {
                call.Fail(type.error());
                return;
            }
            const StringView name = (*type)->Name();
            const auto found = state.entries.find_as(name, StringHash(), StringEqual());
            ReplySubscription(call, name, nullptr, false, found == state.entries.end() ? 0 : RemoveClient(state.entries, found, asker));
        }

        /**
         * @brief Makes the event of `event` from `fields` and delivers it at once: to the by-name subscribers, to the plain ones and to the push
         *
         * Only an event that opted in (`EventOps::clientEmit`) is made, and that is checked before `fields` is read: a client's fields do not set what a
         * type holds that the reflection does not see (a pointer, a view), so such an event would reach its subscribers half made. The optional `root` is
         * not read for its object: it only says whether text of the client may be interned (`allowInterning`), as for `call_method`.
         */
        void HandleEmitGlobal(ControlCall& call, const ControlService& service) {
            const auto type = ReadEventType(call);
            if (!type) {
                call.Fail(type.error());
                return;
            }
            if (!(*type)->events->clientEmit) {
                call.Fail(EnumUtils<EventByNameStatus>::ToString(EventByNameStatus::not_emittable), Format("Event '{}' does not allow clients to emit it", (*type)->Name()));
                return;
            }
            const JsonView params = call.Params();
            const Optional<JsonView> fields = FindParam(params, "fields");
            if (fields && !fields->IsObject()) {
                call.Fail(ControlErrors::kInvalidParams, "'fields' has to be an object");
                return;
            }
            bool allowInterning = false;
            if (FindParam(params, "root")) {
                const auto rootName = RequireParamString(params, "root");
                if (!rootName) {
                    call.Fail(rootName.error());
                    return;
                }
                const ControlRoot* root = service.Roots().Find(*rootName);
                if (root == nullptr) {
                    call.Fail(ReflectionControlErrors::kUnknownRoot, Format("There is no root '{}'", ShownClientText(*rootName)));
                    return;
                }
                allowInterning = root->allowInterning;
            }

            JsonDeserializer reader;
            reader.Load(fields ? *fields : EmptyParamsView());
            const auto emitted = EmitByName((*type)->Name(), reader, EmitOptions{allowInterning});
            if (!emitted) {
                call.Fail(FromEventError(emitted.error()));
                return;
            }
            EventEmitAnswer answer;
            answer.event = TextView((*type)->Name());
            call.ReplyObject(answer);
        }

        /**
         * @brief Makes the payload of an event member of an object from `fields` and delivers it at once to the listeners of that member, by-name or raw, and to the push
         *
         * The order of the refusals is the order of what is read: the root and the object, a `readonly` or `hidden` field on the way (as a write is refused; a subscription is not,
         * it only reads), the member, then whether the payload opted in (`EventFieldDesc::clientEmit`), and only then `fields`: what a client's fields cannot set (a pointer, a view)
         * is why the opt-in comes first. `allowInterning` is the root's, which is also the object. Nothing of the object is read after `EmitByName`: a handler may destroy it.
         */
        void HandleEmitObject(ControlCall& call, const ControlService& service, const ObjectAddress& address) {
            const auto target = ResolveEventTarget(service, address, "emitting an event runs the code of the object", true);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const EventFieldRef member = target->member;
            if (!member.event->clientEmit) {
                call.Fail(EnumUtils<EventByNameStatus>::ToString(EventByNameStatus::not_emittable), Format("Event '{}' does not allow clients to emit it", member.event->name));
                return;
            }
            const Optional<JsonView> fields = FindParam(call.Params(), "fields");
            if (fields && !fields->IsObject()) {
                call.Fail(ControlErrors::kInvalidParams, "'fields' has to be an object");
                return;
            }

            const StringView name = member.event->name;
            JsonDeserializer reader;
            reader.Load(fields ? *fields : EmptyParamsView());
            const auto emitted = EmitByName(target->object, name, reader, EmitOptions{target->allowInterning});
            if (!emitted) {
                call.Fail(FromEventError(emitted.error()));
                return;
            }
            EventEmitAnswer answer;
            answer.event = TextView(name);
            answer.path = TextView(address.objectPath);
            answer.root = TextView(address.root);
            call.ReplyObject(answer);
        }

        void HandleEmit(ControlCall& call, const ControlService& service) {
            const auto address = ReadObjectAddress(call.Params());
            if (!address) {
                call.Fail(address.error());
                return;
            }
            if (*address) {
                HandleEmitObject(call, service, **address);
            } else {
                HandleEmitGlobal(call, service);
            }
        }

    }  // namespace

    void RegisterEventControl(ControlService& service) {
        const IntrusivePtr<EventControlState> state = New<EventControlState>();
        const Thread::Id owner = Thread::CurrentId();
        service.RegisterHandler("subscribe_event", [&service, state, owner](ControlCall& call) { HandleSubscribe(call, service, *state, owner); });
        service.RegisterHandler("unsubscribe_event", [state](ControlCall& call) { HandleUnsubscribe(call, *state); });
        service.RegisterHandler("emit_event", [&service](ControlCall& call) { HandleEmit(call, service); });
        service.SetFrameEndHook(kFrameEndHook, [state] { state->DropGoneClients(); });

        const ControlParamInfo event{"event", "string", false, "A global event: the name of an event type (give this or path)"};
        const ControlParamInfo root{"root", "string", false, "With path: a named object, as schema lists the roots"};
        const ControlParamInfo path{"path", "string", false, "An event of an object: the path from the root, its last segment the event member (panel.first.clicked)"};
        service.DescribeMethod(
            "subscribe_event",
            {"Pushes an event to the clients each time it is delivered: {event, data} for a global event, object_event {root, path, event, data} for an event of an object", {event, root, path}});
        service.DescribeMethod("unsubscribe_event", {"Ends the subscription of this client to an event", {event, root, path}});
        service.DescribeMethod("emit_event", {"Delivers an event that allows clients to emit it, made from its fields",
                                              {event,
                                               {"fields", "object", false, "The fields of the event by name; none for an event with no fields"},
                                               {"root", "string", false, "A named object: its allowInterning lets a field that holds a PoolString be read; with path, the object the event is of"},
                                               path}});
    }

}  // namespace BECore
