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

            ControlService service;
            Vector<String> pushes;
            int64_t nextId = 0;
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

}  // namespace BECore::Tests
