// The control API for global events (Control/EventControl.h): subscribe_event, unsubscribe_event and the push of a delivered event.

#include "EventControlTest.h"

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Threading/Thread.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/FreshText.h>
#include <Events/EventsByName.h>
#include <Generated/EventControlTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace EventControlData;

    namespace {

        size_t PoolStrings() {
            return PoolString::GetStats().stringCount;
        }

        /// The params that name one event
        String EventParams(StringView event) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("event", event);
            writer.EndObject();
            return text;
        }

        /// The params of `emit_event`: the event, and the text of the `fields` and `root` members when they are not empty
        String EmitParams(StringView event, StringView fieldsText = {}, StringView root = {}) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("event", event);
            if (!fieldsText.empty()) {
                writer.Key("fields");
                writer.Raw(fieldsText);
            }
            if (!root.empty()) {
                writer.Member("root", root);
            }
            writer.EndObject();
            return text;
        }

        /// The params that address an event member of an object by root and path
        String ObjectParams(StringView root, StringView path) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("path", path);
            writer.Member("root", root);
            writer.EndObject();
            return text;
        }

        /// The params of `emit_event` of an object: root, path and the text of `fields` when it is not empty
        String EmitObjectParams(StringView root, StringView path, StringView fieldsText = {}) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            if (!fieldsText.empty()) {
                writer.Key("fields");
                writer.Raw(fieldsText);
            }
            writer.Member("path", path);
            writer.Member("root", root);
            writer.EndObject();
            return text;
        }

        /// What a push of an event of an object looks like on the wire
        String ObjectPush(StringView data, StringView event, StringView path, StringView root) {
            return Format(R"({{"data":{{"data":{},"event":"{}","path":"{}","root":"{}"}},"event":"object_event"}})", data, event, path, root);
        }

        /// A plain subscriber of an `EctMoved`: the last one it heard
        class MovedListener : public SubscriptionHolder {
        public:
            MovedListener() {
                Subscribe<EctMoved, &MovedListener::OnMoved>(this);
            }

            int32_t calls = 0;
            int32_t count = 0;
            float ratio = 0.0f;

        private:
            void OnMoved(const EctMoved& event) {
                ++calls;
                count = event.count;
                ratio = event.ratio;
            }
        };

        class EventControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterReflectionControl(service);
                service.Roots().Register("closed", ControlRoot{[] { return TypedRef{}; }});
                service.Roots().Register("open", ControlRoot{[] { return TypedRef{}; }, true});
                service.Roots().Register("panel", ControlRoot{[this] { return TypedRef::Of(*current); }});
                service.Roots().Register("frozen", ControlRoot{[this] { return TypedRef::Of(std::as_const(panel)); }});
                service.Roots().Register("internable", ControlRoot{[this] { return TypedRef::Of(panel); }, true});
                service.Roots().Register("movable", ControlRoot{[this] { return movable ? TypedRef::Of(*movable) : TypedRef{}; }});
                service.SetEventSink([this](const String& text) { pushes.emplace_back(text.c_str(), text.size()); });
            }

            /// Runs one request as @p client (none: the engine's own call) and returns its answer
            ControlReply Ask(StringView method, StringView paramsText, IntrusivePtr<ControlClient> client = {}) {
                ControlReply reply;
                service.Post(MakeRequestText(++nextId, method, paramsText), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); }, std::move(client));
                service.Drain();
                return reply;
            }

            ControlReply Subscribe(StringView event, IntrusivePtr<ControlClient> client = {}) {
                return Ask("subscribe_event", EventParams(event), std::move(client));
            }

            ControlReply Unsubscribe(StringView event, IntrusivePtr<ControlClient> client = {}) {
                return Ask("unsubscribe_event", EventParams(event), std::move(client));
            }

            ControlReply Emit(StringView event, StringView fieldsText = {}, StringView root = {}) {
                return Ask("emit_event", EmitParams(event, fieldsText, root));
            }

            ControlReply SubscribeObject(StringView root, StringView path, IntrusivePtr<ControlClient> client = {}) {
                return Ask("subscribe_event", ObjectParams(root, path), std::move(client));
            }

            ControlReply EmitObject(StringView root, StringView path, StringView fieldsText = {}) {
                return Ask("emit_event", EmitObjectParams(root, path, fieldsText));
            }

            ControlReply UnsubscribeObject(StringView root, StringView path, IntrusivePtr<ControlClient> client = {}) {
                return Ask("unsubscribe_event", ObjectParams(root, path), std::move(client));
            }

            /// A client of a connection, which the service has heard of
            IntrusivePtr<ControlClient> Connect() {
                IntrusivePtr<ControlClient> client = service.OpenConnectionClient();
                service.Drain();
                return client;
            }

            /// The client's end of the connection, seen at the end of the frame the way the application's loop does
            void Disconnect(const IntrusivePtr<ControlClient>& client) {
                service.CloseConnectionClient(client);
                service.Drain();
                service.EndFrame();
            }

            static void ExpectSubscription(const ControlReply& reply, StringView event, bool subscribed, int64_t subscribers) {
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str() << ": " << reply.ErrorMessage().c_str();
                EXPECT_EQ(StringOf(reply.Result(), "event"), String(event));
                EXPECT_EQ(BoolOf(reply.Result(), "subscribed"), subscribed);
                EXPECT_EQ(IntOf(reply.Result(), "subscribers"), subscribers);
            }

            /// The whole answer, as the generated writer puts its keys in order
            static void ExpectObjectSubscription(const ControlReply& reply, StringView event, StringView path, StringView root, bool subscribed, int64_t subscribers) {
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str() << ": " << reply.ErrorMessage().c_str();
                EXPECT_EQ(String(reply.Result().Raw()),
                          Format(R"({{"event":"{}","path":"{}","root":"{}","subscribed":{},"subscribers":{}}})", event, path, root, subscribed ? "true" : "false", subscribers));
            }

            ControlService service;
            Vector<String> pushes;
            int64_t nextId = 0;
            EctPanel panel;
            EctPanel other;
            EctPanel* current = &panel;
            UniquePtr<EctPanel> movable = MakeUnique<EctPanel>();
        };

    }  // namespace

    TEST_F(EventControlTest, SubscribeAnswersTheRegistrysNameAndTheSubscribers) {
        ExpectSubscription(Subscribe("EctMoved"), "EctMoved", true, 1);
        ExpectSubscription(Unsubscribe("EctMoved"), "EctMoved", false, 0);
    }

    TEST_F(EventControlTest, EveryServiceWithTheBuiltinsHasTheMethods) {
        ControlService other;
        RegisterControlBuiltins(other);
        ControlReply reply = CallControlText(other, 1, "subscribe_event", EventParams("EctPing"));
        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
    }

    TEST_F(EventControlTest, TheSchemaListsTheEventsWithWhatAClientMayEmit) {
        const ControlReply reply = Ask("schema", "{}");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView events = MemberOf(reply.Result(), "events");
        ASSERT_TRUE(events.IsArray());
        bool sawMoved = false;
        bool sawClosed = false;
        for (const JsonView entry : events.Items()) {
            const String name = StringOf(entry, "name");
            if (name == "EctMoved") {
                sawMoved = true;
                EXPECT_EQ(BoolOf(entry, "emit"), true);
            } else if (name == "EctClosed") {
                sawClosed = true;
                EXPECT_EQ(BoolOf(entry, "emit"), false);
            }
        }
        EXPECT_TRUE(sawMoved);
        EXPECT_TRUE(sawClosed);
    }

    TEST_F(EventControlTest, DescribeTypeListsTheEventMembersAClientReachesByPath) {
        const ControlReply reply = Ask("describe_type", R"({"name":"EctToggle","fields":["allEvents"]})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView events = MemberOf(reply.Result(), "allEvents");
        ASSERT_TRUE(events.IsArray());
        struct Expected {
            const char* name;
            const char* owner;
            bool emit;
            bool interns;
        };
        // The parent's members first; `locked` opted in but has no default constructor, so a client cannot make it
        const Expected expected[] = {
            {"clicked", "EctButton", true, false}, {"hovered", "EctButton", true, false}, {"noted", "EctButton", false, false},
            {"labelled", "EctButton", true, true}, {"locked", "EctButton", false, false}, {"toggled", "EctToggle", true, false},
        };
        ASSERT_EQ(events.Size(), std::size(expected));
        for (size_t i = 0; i < std::size(expected); ++i) {
            const JsonView entry = ItemAt(events, i);
            EXPECT_EQ(StringOf(entry, "name"), expected[i].name);
            EXPECT_EQ(StringOf(entry, "owner"), expected[i].owner) << expected[i].name;
            EXPECT_EQ(BoolOf(entry, "emit"), expected[i].emit) << expected[i].name;
            EXPECT_EQ(BoolOf(entry, "interns"), expected[i].interns) << expected[i].name;
        }
        EXPECT_EQ(StringOf(ItemAt(events, 0), "payload"), "EctPress");
    }

    TEST_F(EventControlTest, ADeliveredEventIsPushedWithItsFieldsOnce) {
        ASSERT_TRUE(Subscribe("EctMoved").IsOk());

        EctMoved::Emit(3, 0.5f);
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], String(R"({"data":{"count":3,"ratio":0.5},"event":"EctMoved"})"));

        pushes.clear();
        XmlDeserializer fields;
        ASSERT_TRUE(fields.LoadFromString(R"(<root count="3" ratio="0.5"/>)"));
        ASSERT_TRUE(EmitByName("EctMoved", fields).has_value());
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], String(R"({"data":{"count":3,"ratio":0.5},"event":"EctMoved"})"));
    }

    TEST_F(EventControlTest, AFieldlessEventPushesEmptyData) {
        ASSERT_TRUE(Subscribe("EctPing").IsOk());

        EctPing::Emit();
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], String(R"({"data":{},"event":"EctPing"})"));
    }

    TEST_F(EventControlTest, AnEventNobodySubscribedToIsNotPushed) {
        EctMoved::Emit(1, 1.0f);
        EXPECT_TRUE(pushes.empty());

        ASSERT_TRUE(Subscribe("EctMoved").IsOk());
        EctPing::Emit();
        EXPECT_TRUE(pushes.empty());
    }

    TEST_F(EventControlTest, ASecondSubscribeOfTheSameClientChangesNothing) {
        const IntrusivePtr<ControlClient> client = Connect();
        ExpectSubscription(Subscribe("EctMoved", client), "EctMoved", true, 1);
        ExpectSubscription(Subscribe("EctMoved", client), "EctMoved", true, 1);

        EctMoved::Emit(1, 1.0f);
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, TwoClientsShareOnePushPerEvent) {
        const IntrusivePtr<ControlClient> first = Connect();
        const IntrusivePtr<ControlClient> second = Connect();
        ExpectSubscription(Subscribe("EctMoved", first), "EctMoved", true, 1);
        ExpectSubscription(Subscribe("EctMoved", second), "EctMoved", true, 2);

        EctMoved::Emit(1, 1.0f);
        EXPECT_EQ(pushes.size(), 1u);

        ExpectSubscription(Unsubscribe("EctMoved", first), "EctMoved", false, 1);
        EctMoved::Emit(2, 1.0f);
        EXPECT_EQ(pushes.size(), 2u);

        ExpectSubscription(Unsubscribe("EctMoved", second), "EctMoved", false, 0);
        EctMoved::Emit(3, 1.0f);
        EXPECT_EQ(pushes.size(), 2u);
    }

    TEST_F(EventControlTest, UnsubscribeWithoutASubscriptionChangesNothing) {
        const IntrusivePtr<ControlClient> first = Connect();
        const IntrusivePtr<ControlClient> second = Connect();
        ExpectSubscription(Unsubscribe("EctMoved", first), "EctMoved", false, 0);

        ASSERT_TRUE(Subscribe("EctMoved", first).IsOk());
        ExpectSubscription(Unsubscribe("EctMoved", second), "EctMoved", false, 1);
        EctMoved::Emit(1, 1.0f);
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, AClosedConnectionLosesItsSubscriptionAtTheEndOfTheFrame) {
        const IntrusivePtr<ControlClient> leaving = Connect();
        const IntrusivePtr<ControlClient> staying = Connect();
        ASSERT_TRUE(Subscribe("EctMoved", leaving).IsOk());
        ASSERT_TRUE(Subscribe("EctMoved", staying).IsOk());

        Disconnect(leaving);
        ExpectSubscription(Unsubscribe("EctMoved", leaving), "EctMoved", false, 1);
        EctMoved::Emit(1, 1.0f);
        EXPECT_EQ(pushes.size(), 1u);

        Disconnect(staying);
        pushes.clear();
        EctMoved::Emit(2, 1.0f);
        EXPECT_TRUE(pushes.empty());

        const IntrusivePtr<ControlClient> later = Connect();
        ExpectSubscription(Subscribe("EctMoved", later), "EctMoved", true, 1);
    }

    TEST_F(EventControlTest, ALocalClientAndTheEnginesOwnCallAreNeverDropped) {
        const IntrusivePtr<ControlClient> local = service.OpenLocalClient("tool");
        ASSERT_TRUE(Subscribe("EctMoved", local).IsOk());
        ASSERT_TRUE(Subscribe("EctPing").IsOk());

        service.EndFrame();
        service.EndFrame();
        EctMoved::Emit(1, 1.0f);
        EctPing::Emit();
        EXPECT_EQ(pushes.size(), 2u);
    }

    TEST_F(EventControlTest, ARefusedRequestChangesNothingAndInternsNothing) {
        ASSERT_TRUE(Subscribe("EctPing").IsOk());
        const String fresh = FreshText("ect_client_event");
        const String longName(10000, 'x');
        const size_t poolBefore = PoolStrings();

        struct Case {
            StringView method;
            String params;
            StringView code;
        };
        const Vector<Case> cases = {
            {"subscribe_event", EventParams(fresh), "unknown_event"},          {"unsubscribe_event", EventParams(fresh), "unknown_event"},
            {"subscribe_event", EventParams(longName), "unknown_event"},       {"subscribe_event", EventParams("EctData"), "not_dispatchable"},
            {"unsubscribe_event", EventParams("EctData"), "not_dispatchable"}, {"subscribe_event", "{}", "invalid_params"},
            {"subscribe_event", R"({"event":5})", "invalid_params"},           {"unsubscribe_event", R"({"event":null})", "invalid_params"},
        };
        for (const Case& refused : cases) {
            const ControlReply reply = Ask(refused.method, refused.params);
            EXPECT_FALSE(reply.IsOk()) << refused.params.c_str();
            EXPECT_EQ(reply.ErrorCode(), String(refused.code)) << refused.params.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_LT(reply.ErrorMessage().size(), 300u);
        }

        EXPECT_EQ(PoolStrings(), poolBefore);
        EXPECT_FALSE(PoolString::Find(fresh).has_value());
        ExpectSubscription(Subscribe("EctPing"), "EctPing", true, 1);
        EctPing::Emit();
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, AnEventWithAPoolStringIsSubscribedToAndPushesItsText) {
        ASSERT_TRUE(Subscribe("EctTagged").IsOk());

        EctTagged event;
        event.tag = PoolString::Intern(FreshText("ect_tag"));
        event.code = 4;
        const String expected = Format(R"({{"data":{{"tag":"{}","code":4}},"event":"EctTagged"}})", event.tag.ToStringView());
        EctTagged::Emit(event);

        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], expected);
    }

    TEST_F(EventControlTest, EmitEventDeliversTheEventToEverySubscriberAndPushesIt) {
        ASSERT_TRUE(Subscribe("EctMoved").IsOk());
        const MovedListener listener;
        EventSubscriptions byName;
        int32_t byNameCount = 0;
        ASSERT_TRUE(byName.Subscribe("EctMoved", [&byNameCount](const EventView& view) { byNameCount = view.As<EctMoved>()->count; }).has_value());

        const ControlReply reply = Emit("EctMoved", R"({"count":7,"ratio":0.25})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(reply.Result(), "event"), "EctMoved");
        EXPECT_EQ(listener.calls, 1);
        EXPECT_EQ(listener.count, 7);
        EXPECT_FLOAT_EQ(listener.ratio, 0.25f);
        EXPECT_EQ(byNameCount, 7);
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], String(R"({"data":{"count":7,"ratio":0.25},"event":"EctMoved"})"));
    }

    TEST_F(EventControlTest, EmitEventMakesAFieldlessEventAndTakesMissingFieldsAsDefaults) {
        ASSERT_TRUE(Subscribe("EctPing").IsOk());
        ASSERT_TRUE(Subscribe("EctMoved").IsOk());

        EXPECT_TRUE(Emit("EctPing").IsOk());
        EXPECT_TRUE(Emit("EctPing", "{}").IsOk());
        EXPECT_TRUE(Emit("EctMoved", R"({"count":2})").IsOk());

        ASSERT_EQ(pushes.size(), 3u);
        EXPECT_EQ(pushes[0], String(R"({"data":{},"event":"EctPing"})"));
        EXPECT_EQ(pushes[2], String(R"({"data":{"count":2,"ratio":0.0},"event":"EctMoved"})"));
    }

    TEST_F(EventControlTest, ARefusedEmitDeliversNothingAndInternsNothing) {
        const MovedListener listener;
        EventSubscriptions byName;
        int32_t heard = 0;
        for (const StringView name : {"EctMoved", "EctClosed", "EctSealed", "EctTagged"}) {
            ASSERT_TRUE(byName.Subscribe(name, [&heard](const EventView&) { ++heard; }).has_value());
            ASSERT_TRUE(Subscribe(name).IsOk());
        }
        const String fresh = FreshText("ect_emitted_text");
        const String freshFields = Format(R"({{"tag":"{}"}})", fresh);
        const String longName(10000, 'x');
        const size_t poolBefore = PoolStrings();

        struct Case {
            String params;
            StringView code;
        };
        const Vector<Case> cases = {
            {EmitParams(longName), "unknown_event"},
            {EmitParams("EctData"), "not_dispatchable"},
            {EmitParams("EctClosed", R"({"code":1})"), "not_emittable"},
            {EmitParams("EctClosed", "5"), "not_emittable"},
            {EmitParams("EctSealed", R"({"code":1})"), "not_emittable"},
            {EmitParams("EctMoved", R"({"count":"many"})"), "bad_fields"},
            {EmitParams("EctMoved", R"({"count":1,"ratoi":2})"), "bad_fields"},
            {EmitParams("EctMoved", "5"), "invalid_params"},
            {EmitParams("EctMoved", "[]"), "invalid_params"},
            {"{}", "invalid_params"},
            {R"({"event":["EctMoved"]})", "invalid_params"},
            {EmitParams("EctTagged", freshFields), "interning"},
            {EmitParams("EctTagged", freshFields, "closed"), "interning"},
            {EmitParams("EctTagged", freshFields, "nowhere"), "unknown_root"},
            {R"({"event":"EctMoved","root":5})", "invalid_params"},
        };
        for (const Case& refused : cases) {
            const ControlReply reply = Ask("emit_event", refused.params);
            EXPECT_FALSE(reply.IsOk()) << refused.params.c_str();
            EXPECT_EQ(reply.ErrorCode(), String(refused.code)) << refused.params.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_LT(reply.ErrorMessage().size(), 300u) << refused.params.c_str();
        }

        EXPECT_EQ(heard, 0);
        EXPECT_EQ(listener.calls, 0);
        EXPECT_TRUE(pushes.empty());
        EXPECT_EQ(PoolStrings(), poolBefore);
        EXPECT_FALSE(PoolString::Find(fresh).has_value());
    }

    TEST_F(EventControlTest, AnEventThatDidNotOptInSaysSo) {
        const ControlReply reply = Emit("EctClosed", R"({"code":1})");
        EXPECT_EQ(reply.ErrorCode(), "not_emittable");
        EXPECT_NE(reply.ErrorMessage().find("does not allow clients"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_F(EventControlTest, ARootThatAllowsInterningLetsAnEventWithAPoolStringBeRead) {
        ASSERT_TRUE(Subscribe("EctTagged").IsOk());
        const String fresh = FreshText("ect_allowed_text");

        const ControlReply reply = Emit("EctTagged", Format(R"({{"tag":"{}","code":2}})", fresh), "open");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_TRUE(PoolString::Find(fresh).has_value());
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], Format(R"({{"data":{{"tag":"{}","code":2}},"event":"EctTagged"}})", fresh));
    }

    TEST_F(EventControlTest, ASubscriberThatPostsRequestsWhileItIsDeliveredToIsSafe) {
        const IntrusivePtr<ControlClient> client = Connect();
        ASSERT_TRUE(Subscribe("EctMoved", client).IsOk());
        ASSERT_TRUE(Subscribe("EctPing", client).IsOk());
        EventSubscriptions byName;
        ASSERT_TRUE(byName
                        .Subscribe("EctMoved",
                                   [this, &client](const EventView&) {
                                       service.Post(MakeRequestText(100, "emit_event", EmitParams("EctPing")), [](const String&) {}, client);
                                       service.Post(MakeRequestText(101, "unsubscribe_event", EventParams("EctMoved")), [](const String&) {}, client);
                                   })
                        .has_value());

        ASSERT_TRUE(Emit("EctMoved", R"({"count":1})").IsOk());
        ASSERT_EQ(pushes.size(), 1u);

        service.Drain();
        ASSERT_EQ(pushes.size(), 2u);
        EXPECT_EQ(pushes[1], String(R"({"data":{},"event":"EctPing"})"));

        EctMoved::Emit(5, 1.0f);
        EXPECT_EQ(pushes.size(), 2u);
    }

    TEST_F(EventControlTest, AnEventDeliveredOnAnotherThreadIsNotPushed) {
        if constexpr (!Thread::kAvailable) {
            GTEST_SKIP() << "no threads in this build";
        }
        ASSERT_TRUE(Subscribe("EctMoved").IsOk());

        Thread emitter("EventControlEmitter", [] { EctMoved::Emit(1, 1.0f); });
        emitter.join();
        EXPECT_TRUE(pushes.empty());

        EctMoved::Emit(2, 1.0f);
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, TheSubscriptionsEndWithTheService) {
        {
            ControlService shortLived;
            RegisterReflectionControl(shortLived);
            Vector<String> seen;
            shortLived.SetEventSink([&seen](const String& text) { seen.push_back(text); });
            ASSERT_TRUE(CallControlText(shortLived, 1, "subscribe_event", EventParams("EctMoved")).IsOk());
            EctMoved::Emit(1, 1.0f);
            EXPECT_EQ(seen.size(), 1u);
        }

        EctMoved::Emit(2, 1.0f);
        EXPECT_TRUE(pushes.empty());
    }

    TEST_F(EventControlTest, RegisteringAgainReplacesTheSubscriptions) {
        ASSERT_TRUE(Subscribe("EctMoved").IsOk());

        RegisterReflectionControl(service);
        EctMoved::Emit(1, 1.0f);
        EXPECT_TRUE(pushes.empty());
        ExpectSubscription(Subscribe("EctMoved"), "EctMoved", true, 1);
    }

    TEST_F(EventControlTest, ASecondPushOfTheSameEventAllocatesNothing) {
        size_t sunk = 0;
        service.SetEventSink([&sunk](const String&) { ++sunk; });
        ASSERT_TRUE(Subscribe("EctMoved").IsOk());
        EctMoved::Emit(1, 0.5f);
        ASSERT_EQ(sunk, 1u);

        ExpectNoAllocations([] { EctMoved::Emit(2, 0.25f); });
        EXPECT_EQ(sunk, 2u);
    }

    // =========================================================================
    // The events of an object: subscribe_event / unsubscribe_event with root and path
    // =========================================================================

    TEST_F(EventControlTest, AnEventOfAnObjectIsSubscribedToByRootAndPathAndPushedOnce) {
        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked"), "clicked", "first", "panel", true, 1);

        panel.first._clicked.Emit(EctPress{.count = 3, .ratio = 0.5f});
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":3,"ratio":0.5})", "clicked", "first", "panel"));

        pushes.clear();
        XmlDeserializer fields;
        ASSERT_TRUE(fields.LoadFromString(R"(<root count="4" ratio="0.25"/>)"));
        ASSERT_TRUE(EmitByName(TypedRef::Of(panel.first), "clicked", fields).has_value());
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":4,"ratio":0.25})", "clicked", "first", "panel"));
    }

    TEST_F(EventControlTest, AFieldlessEventOfAnObjectPushesEmptyData) {
        ASSERT_TRUE(SubscribeObject("panel", "first.hovered").IsOk());

        panel.first.hovered.Emit(EctPressPing{});
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush("{}", "hovered", "first", "panel"));
    }

    TEST_F(EventControlTest, AMemberOfTheRootsOwnObjectHasAnEmptyPath) {
        ExpectObjectSubscription(SubscribeObject("panel", "changed"), "changed", "", "panel", true, 1);

        panel._changed.Emit(EctPress{.count = 1});
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":1,"ratio":0.0})", "changed", "", "panel"));
    }

    TEST_F(EventControlTest, AParentsMemberAndAnObjectBehindAFieldAreReached) {
        ExpectObjectSubscription(SubscribeObject("panel", "second.clicked"), "clicked", "second", "panel", true, 1);
        ExpectObjectSubscription(SubscribeObject("panel", "second.toggled"), "toggled", "second", "panel", true, 1);

        panel.second._clicked.Emit(EctPress{.count = 2});
        panel.second._toggled.Emit(EctPressPing{});
        panel.first._clicked.Emit(EctPress{.count = 9});
        ASSERT_EQ(pushes.size(), 2u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":2,"ratio":0.0})", "clicked", "second", "panel"));
        EXPECT_EQ(pushes[1], ObjectPush("{}", "toggled", "second", "panel"));
    }

    TEST_F(EventControlTest, TwoClientsShareOneSubscriptionOfAnObjectAndAnotherPathKeepsItsOwn) {
        const IntrusivePtr<ControlClient> first = Connect();
        const IntrusivePtr<ControlClient> second = Connect();
        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked", first), "clicked", "first", "panel", true, 1);
        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked", first), "clicked", "first", "panel", true, 1);
        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked", second), "clicked", "first", "panel", true, 2);
        ExpectObjectSubscription(SubscribeObject("panel", "second.clicked", second), "clicked", "second", "panel", true, 1);

        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 1u);

        ExpectObjectSubscription(UnsubscribeObject("panel", "first.clicked", first), "clicked", "first", "panel", false, 1);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);

        ExpectObjectSubscription(UnsubscribeObject("panel", "first.clicked", second), "clicked", "first", "panel", false, 0);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);
        panel.second._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 3u);
    }

    TEST_F(EventControlTest, UnsubscribeOfAnObjectWithoutASubscriptionChangesNothing) {
        const IntrusivePtr<ControlClient> first = Connect();
        const IntrusivePtr<ControlClient> second = Connect();
        ExpectObjectSubscription(UnsubscribeObject("panel", "first.clicked", first), "clicked", "first", "panel", false, 0);

        ASSERT_TRUE(SubscribeObject("panel", "first.clicked", first).IsOk());
        ExpectObjectSubscription(UnsubscribeObject("panel", "first.clicked", second), "clicked", "first", "panel", false, 1);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, AClosedConnectionLosesItsSubscriptionToAnObjectButALocalClientKeepsIt) {
        const IntrusivePtr<ControlClient> leaving = Connect();
        const IntrusivePtr<ControlClient> local = service.OpenLocalClient("tool");
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked", leaving).IsOk());
        ASSERT_TRUE(SubscribeObject("panel", "first.hovered", local).IsOk());

        Disconnect(leaving);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_TRUE(pushes.empty());
        panel.first.hovered.Emit(EctPressPing{});
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, AnObjectThatDiesPushesNothingAndItsEntryEndsAtTheFrameEnd) {
        ASSERT_TRUE(SubscribeObject("movable", "first.clicked").IsOk());
        movable->first._clicked.Emit(EctPress{});
        ASSERT_EQ(pushes.size(), 1u);

        movable.reset();
        service.EndFrame();
        EXPECT_EQ(pushes.size(), 1u);

        movable = MakeUnique<EctPanel>();
        ExpectObjectSubscription(SubscribeObject("movable", "first.clicked"), "clicked", "first", "movable", true, 1);
        movable->first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);
    }

    TEST_F(EventControlTest, ASubscribeBetweenTheDeathAndTheFrameEndRebindsAndKeepsTheClients) {
        const IntrusivePtr<ControlClient> first = Connect();
        const IntrusivePtr<ControlClient> second = Connect();
        ASSERT_TRUE(SubscribeObject("movable", "first.clicked", first).IsOk());

        movable.reset();
        movable = MakeUnique<EctPanel>();
        ExpectObjectSubscription(SubscribeObject("movable", "first.clicked", second), "clicked", "first", "movable", true, 2);
        movable->first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 1u);

        service.EndFrame();
        movable->first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);
        ExpectObjectSubscription(UnsubscribeObject("movable", "first.clicked", first), "clicked", "first", "movable", false, 1);
    }

    TEST_F(EventControlTest, ARootThatNamesAnotherObjectNowIsRebound) {
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());
        panel.first._clicked.Emit(EctPress{});
        ASSERT_EQ(pushes.size(), 1u);

        current = &other;
        // Still bound to the first object until a client asks again
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);

        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked"), "clicked", "first", "panel", true, 1);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);
        other.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 3u);
    }

    TEST_F(EventControlTest, UnsubscribeOfAnObjectThatDiedOrOfARootWithNoObjectAnswersAndDropsTheClient) {
        const IntrusivePtr<ControlClient> client = Connect();
        ASSERT_TRUE(SubscribeObject("movable", "first.clicked", client).IsOk());
        movable.reset();

        ExpectObjectSubscription(UnsubscribeObject("movable", "first.clicked", client), "clicked", "first", "movable", false, 0);
        ExpectObjectSubscription(UnsubscribeObject("movable", "first.clicked", client), "clicked", "first", "movable", false, 0);
        ExpectObjectSubscription(UnsubscribeObject("closed", "first.clicked", client), "clicked", "first", "closed", false, 0);
        ExpectObjectSubscription(UnsubscribeObject("nowhere", "first.clicked", client), "clicked", "first", "nowhere", false, 0);
    }

    TEST_F(EventControlTest, ARefusedSubscribeToAnObjectChangesNothingAndInternsNothing) {
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());
        const String fresh = FreshText("ect_client_path");
        const String longPath(10000, 'x');
        const size_t poolBefore = PoolStrings();

        struct Case {
            String params;
            StringView code;
        };
        // What the text of the request decides: both methods refuse it
        const Vector<Case> badText = {
            {ObjectParams("panel", "first..clicked"), "invalid_path"},
            {ObjectParams("panel", longPath), "invalid_path"},
            {ObjectParams("panel", "first.clicked[0]"), "invalid_params"},
            {ObjectParams("panel", ""), "invalid_params"},
            {R"({"root":"panel","event":"EctMoved","path":"first.clicked"})", "invalid_params"},
            {R"({"path":"first.clicked"})", "invalid_params"},
            {R"({"root":5,"path":"first.clicked"})", "invalid_params"},
            {R"({"root":"panel","path":5})", "invalid_params"},
            {R"({"root":"panel"})", "invalid_params"},
        };
        // What the object decides: only subscribe resolves it
        const Vector<Case> badObject = {
            {ObjectParams("nowhere", "first.clicked"), "unknown_root"}, {ObjectParams("closed", "first.clicked"), "no_object"}, {ObjectParams("frozen", "first.clicked"), "const_object"},
            {ObjectParams("panel", "first.nothing"), "unknown_event"},  {ObjectParams("panel", fresh), "unknown_event"},        {ObjectParams("panel", "first.clicked.deeper"), "not_found"},
            {ObjectParams("panel", "list[0].clicked"), "not_found"},    {ObjectParams("panel", "list.clicked"), "not_found"},   {ObjectParams("panel", "missing.clicked"), "not_found"},
            {ObjectParams("panel", "number.clicked"), "type_mismatch"},
        };
        for (const StringView method : {"subscribe_event", "unsubscribe_event"}) {
            for (const Case& refused : badText) {
                const ControlReply reply = Ask(method, refused.params);
                EXPECT_FALSE(reply.IsOk()) << method.data() << ' ' << refused.params.c_str();
                EXPECT_EQ(reply.ErrorCode(), String(refused.code)) << refused.params.c_str() << ": " << reply.ErrorMessage().c_str();
                EXPECT_LT(reply.ErrorMessage().size(), 600u) << refused.params.c_str();
            }
        }
        for (const Case& refused : badObject) {
            const ControlReply reply = Ask("subscribe_event", refused.params);
            EXPECT_FALSE(reply.IsOk()) << refused.params.c_str();
            EXPECT_EQ(reply.ErrorCode(), String(refused.code)) << refused.params.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_LT(reply.ErrorMessage().size(), 600u) << refused.params.c_str();
            EXPECT_TRUE(Ask("unsubscribe_event", refused.params).IsOk()) << refused.params.c_str();
        }

        EXPECT_EQ(PoolStrings(), poolBefore);
        EXPECT_FALSE(PoolString::Find(fresh).has_value());
        panel.first._clicked.Emit(EctPress{});
        ASSERT_EQ(pushes.size(), 1u);
        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked"), "clicked", "first", "panel", true, 1);
    }

    TEST_F(EventControlTest, AGlobalSubscriptionAndAnObjectsDoNotTouchEachOther) {
        const IntrusivePtr<ControlClient> client = Connect();
        ASSERT_TRUE(Subscribe("EctMoved", client).IsOk());
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked", client).IsOk());

        ExpectSubscription(Unsubscribe("EctMoved", client), "EctMoved", false, 0);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 1u);
        EctMoved::Emit(1, 1.0f);
        EXPECT_EQ(pushes.size(), 1u);

        ASSERT_TRUE(Subscribe("EctMoved", client).IsOk());
        ExpectObjectSubscription(UnsubscribeObject("panel", "first.clicked", client), "clicked", "first", "panel", false, 0);
        EctMoved::Emit(2, 1.0f);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 2u);
    }

    TEST_F(EventControlTest, ASubscriberThatPostsRequestsWhileAnObjectEventIsDeliveredIsSafe) {
        const IntrusivePtr<ControlClient> client = Connect();
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked", client).IsOk());
        // The sink runs inside the delivery; the request that ends the subscription runs there too, so the entry goes while its handler is on the stack
        service.SetEventSink([this, &client](const String& text) {
            pushes.emplace_back(text.c_str(), text.size());
            service.Post(MakeRequestText(200, "unsubscribe_event", ObjectParams("panel", "first.clicked")), [](const String&) {}, client);
            service.Drain();
        });

        panel.first._clicked.Emit(EctPress{});
        ASSERT_EQ(pushes.size(), 1u);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, AnObjectEventDeliveredOnAnotherThreadIsNotPushed) {
        if constexpr (!Thread::kAvailable) {
            GTEST_SKIP() << "no threads in this build";
        }
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());

        Thread emitter("EventControlObjectEmitter", [this] { panel.first._clicked.Emit(EctPress{}); });
        emitter.join();
        EXPECT_TRUE(pushes.empty());

        panel.first._clicked.Emit(EctPress{});
        EXPECT_EQ(pushes.size(), 1u);
    }

    TEST_F(EventControlTest, TheObjectSubscriptionsEndWithTheServiceAndRegisteringAgainReplacesThem) {
        {
            ControlService shortLived;
            RegisterReflectionControl(shortLived);
            shortLived.Roots().Register("panel", ControlRoot{[this] { return TypedRef::Of(panel); }});
            Vector<String> seen;
            shortLived.SetEventSink([&seen](const String& text) { seen.push_back(text); });
            ASSERT_TRUE(CallControlText(shortLived, 1, "subscribe_event", ObjectParams("panel", "first.clicked")).IsOk());
            panel.first._clicked.Emit(EctPress{});
            EXPECT_EQ(seen.size(), 1u);
        }
        panel.first._clicked.Emit(EctPress{});
        EXPECT_TRUE(pushes.empty());

        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());
        RegisterReflectionControl(service);
        panel.first._clicked.Emit(EctPress{});
        EXPECT_TRUE(pushes.empty());
        ExpectObjectSubscription(SubscribeObject("panel", "first.clicked"), "clicked", "first", "panel", true, 1);
    }

    TEST_F(EventControlTest, ASecondPushOfTheSameEventOfAnObjectAllocatesNothing) {
        size_t sunk = 0;
        service.SetEventSink([&sunk](const String&) { ++sunk; });
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());
        panel.first._clicked.Emit(EctPress{.count = 1});
        ASSERT_EQ(sunk, 1u);

        ExpectNoAllocations([this] { panel.first._clicked.Emit(EctPress{.count = 2}); });
        EXPECT_EQ(sunk, 2u);
    }

    // =========================================================================
    // emit_event with root and path
    // =========================================================================

    TEST_F(EventControlTest, EmitEventOfAnObjectDeliversTheEventToEveryListenerOfTheMemberAndPushesIt) {
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());
        EventSubscriptions byName;
        int32_t byNameCount = 0;
        ASSERT_TRUE(byName.Subscribe(TypedRef::Of(panel.first), "clicked", [&byNameCount](const EventView& view) { byNameCount = view.As<EctPress>()->count; }).has_value());
        ObjectEventLink link;
        int32_t raw = 0;
        panel.first._clicked.Channel().Connect(link, &raw, [](void* instance, const void*) { ++*static_cast<int32_t*>(instance); });
        int32_t untouched = 0;
        ObjectEventLink otherLink;
        panel.second._clicked.Channel().Connect(otherLink, &untouched, [](void* instance, const void*) { ++*static_cast<int32_t*>(instance); });

        const ControlReply reply = EmitObject("panel", "first.clicked", R"({"count":7,"ratio":0.25})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str() << ": " << reply.ErrorMessage().c_str();
        EXPECT_EQ(String(reply.Result().Raw()), String(R"({"event":"clicked","path":"first","root":"panel"})"));
        EXPECT_EQ(byNameCount, 7);
        EXPECT_EQ(raw, 1);
        EXPECT_EQ(untouched, 0);
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":7,"ratio":0.25})", "clicked", "first", "panel"));
    }

    TEST_F(EventControlTest, EmitEventOfAnObjectMakesAFieldlessPayloadAndTakesMissingFieldsAsDefaults) {
        ASSERT_TRUE(SubscribeObject("panel", "first.hovered").IsOk());
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked").IsOk());
        ASSERT_TRUE(SubscribeObject("panel", "changed").IsOk());

        EXPECT_TRUE(EmitObject("panel", "first.hovered").IsOk());
        EXPECT_TRUE(EmitObject("panel", "first.hovered", "{}").IsOk());
        EXPECT_TRUE(EmitObject("panel", "first.clicked", R"({"count":2})").IsOk());
        const ControlReply own = EmitObject("panel", "changed");
        ASSERT_TRUE(own.IsOk());
        EXPECT_EQ(String(own.Result().Raw()), String(R"({"event":"changed","path":"","root":"panel"})"));

        ASSERT_EQ(pushes.size(), 4u);
        EXPECT_EQ(pushes[0], ObjectPush("{}", "hovered", "first", "panel"));
        EXPECT_EQ(pushes[2], ObjectPush(R"({"count":2,"ratio":0.0})", "clicked", "first", "panel"));
        EXPECT_EQ(pushes[3], ObjectPush(R"({"count":0,"ratio":0.0})", "changed", "", "panel"));
    }

    TEST_F(EventControlTest, ARefusedEmitToAnObjectDeliversNothingAndInternsNothing) {
        EventSubscriptions byName;
        int32_t heard = 0;
        for (const StringView member : {"clicked", "hovered", "noted", "labelled", "locked"}) {
            ASSERT_TRUE(byName.Subscribe(TypedRef::Of(panel.first), member, [&heard](const EventView&) { ++heard; }).has_value());
            ASSERT_TRUE(SubscribeObject("panel", Format("first.{}", member)).IsOk());
        }
        const String fresh = FreshText("ect_emitted_object_text");
        const String freshFields = Format(R"({{"tag":"{}"}})", fresh);
        const String longPath(10000, 'x');
        const size_t poolBefore = PoolStrings();

        struct Case {
            String params;
            StringView code;
        };
        const Vector<Case> cases = {
            {EmitObjectParams("nowhere", "first.clicked"), "unknown_root"},
            {EmitObjectParams("closed", "first.clicked"), "no_object"},
            {EmitObjectParams("frozen", "first.clicked"), "const_object"},
            {EmitObjectParams("panel", "locked.clicked"), "read_only"},
            {EmitObjectParams("panel", "secret.clicked"), "hidden"},
            {EmitObjectParams("panel", "first.nothing"), "unknown_event"},
            {EmitObjectParams("panel", "list[0].clicked"), "not_found"},
            {EmitObjectParams("panel", "number.clicked"), "type_mismatch"},
            {EmitObjectParams("panel", longPath), "invalid_path"},
            {EmitObjectParams("panel", "first.noted", R"({"code":1})"), "not_emittable"},
            {EmitObjectParams("panel", "first.noted", "5"), "not_emittable"},
            {EmitObjectParams("panel", "first.locked", R"({"code":1})"), "not_emittable"},
            {EmitObjectParams("panel", "first.clicked", R"({"count":"many"})"), "bad_fields"},
            {EmitObjectParams("panel", "first.clicked", R"({"count":1,"ratoi":2})"), "bad_fields"},
            {EmitObjectParams("panel", "first.clicked", "5"), "invalid_params"},
            {EmitObjectParams("panel", "first.clicked", "[]"), "invalid_params"},
            {R"({"root":"panel","event":"EctMoved","path":"first.clicked"})", "invalid_params"},
            {R"({"path":"first.clicked"})", "invalid_params"},
            {R"({"root":"panel","path":5})", "invalid_params"},
            {EmitObjectParams("panel", "first.labelled", freshFields), "interning"},
        };
        for (const Case& refused : cases) {
            const ControlReply reply = Ask("emit_event", refused.params);
            EXPECT_FALSE(reply.IsOk()) << refused.params.c_str();
            EXPECT_EQ(reply.ErrorCode(), String(refused.code)) << refused.params.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_LT(reply.ErrorMessage().size(), 600u) << refused.params.c_str();
        }

        EXPECT_EQ(heard, 0);
        EXPECT_TRUE(pushes.empty());
        EXPECT_EQ(PoolStrings(), poolBefore);
        EXPECT_FALSE(PoolString::Find(fresh).has_value());
    }

    TEST_F(EventControlTest, APayloadThatDidNotOptInSaysSoBeforeItsFieldsAreRead) {
        const ControlReply reply = EmitObject("panel", "first.noted", R"({"code":"not a number"})");
        EXPECT_EQ(reply.ErrorCode(), "not_emittable");
        EXPECT_NE(reply.ErrorMessage().find("does not allow clients"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_F(EventControlTest, ASubscriptionPassesAReadonlyOrHiddenFieldThatAnEmitRefuses) {
        EXPECT_TRUE(SubscribeObject("panel", "locked.clicked").IsOk());
        EXPECT_TRUE(SubscribeObject("panel", "secret.clicked").IsOk());
    }

    TEST_F(EventControlTest, ARootThatAllowsInterningLetsAPayloadWithAPoolStringBeRead) {
        ASSERT_TRUE(SubscribeObject("internable", "first.labelled").IsOk());
        const String fresh = FreshText("ect_allowed_object_text");

        const ControlReply reply = EmitObject("internable", "first.labelled", Format(R"({{"tag":"{}"}})", fresh));
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_TRUE(PoolString::Find(fresh).has_value());
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush(Format(R"({{"tag":"{}"}})", fresh), "labelled", "first", "internable"));
    }

    TEST_F(EventControlTest, AListenerThatEmitsAnotherEventOrPostsAnUnsubscribeWhileItRunsIsSafe) {
        const IntrusivePtr<ControlClient> client = Connect();
        ASSERT_TRUE(SubscribeObject("panel", "first.clicked", client).IsOk());
        ASSERT_TRUE(SubscribeObject("panel", "second.clicked", client).IsOk());
        EventSubscriptions byName;
        ASSERT_TRUE(byName
                        .Subscribe(TypedRef::Of(panel.first), "clicked",
                                   [this, &client](const EventView&) {
                                       panel.second._clicked.Emit(EctPress{.count = 5});
                                       service.Post(MakeRequestText(300, "unsubscribe_event", ObjectParams("panel", "first.clicked")), [](const String&) {}, client);
                                   })
                        .has_value());

        ASSERT_TRUE(EmitObject("panel", "first.clicked").IsOk());
        ASSERT_EQ(pushes.size(), 2u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":5,"ratio":0.0})", "clicked", "second", "panel"));

        // The listener still emits the second event; the first one is no longer pushed
        service.Drain();
        pushes.clear();
        panel.first._clicked.Emit(EctPress{});
        ASSERT_EQ(pushes.size(), 1u);
        EXPECT_EQ(pushes[0], ObjectPush(R"({"count":5,"ratio":0.0})", "clicked", "second", "panel"));
    }

    TEST_F(EventControlTest, AHandlerThatDestroysTheObjectDoesNotMakeTheControlTouchItAfterTheDelivery) {
        struct Killer {
            UniquePtr<EctPanel>* object = nullptr;
        } killer{&movable};
        ObjectEventLink link;
        movable->first._clicked.Channel().Connect(link, &killer, [](void* instance, const void*) { static_cast<Killer*>(instance)->object->reset(); });
        ASSERT_TRUE(SubscribeObject("movable", "first.clicked").IsOk());

        const ControlReply reply = EmitObject("movable", "first.clicked", R"({"count":1})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str() << ": " << reply.ErrorMessage().c_str();
        EXPECT_EQ(String(reply.Result().Raw()), String(R"({"event":"clicked","path":"first","root":"movable"})"));
        EXPECT_EQ(movable, nullptr);
        service.EndFrame();
    }

    TEST_F(EventControlTest, ANullMemberOfARequestIsOneLeftOut) {
        const ControlReply subscribed = Ask("subscribe_event", R"({"event":"EctPing","path":null})");
        const ControlReply emitted = Ask("emit_event", R"({"event":"EctPing","fields":null,"root":null,"path":null})");

        EXPECT_TRUE(subscribed.IsOk()) << subscribed.ErrorMessage().c_str();
        EXPECT_TRUE(emitted.IsOk()) << emitted.ErrorMessage().c_str();
    }

}  // namespace BECore::Tests
