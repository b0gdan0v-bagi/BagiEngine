// The global events by name: the hook of the type registry that reaches the channel of an event by its type (`TypeInfo::events`,
// Reflection/EventOps.h), `EventSubscriptions`, `EmitByName` and `EnqueueByName`. The events of one object are in ObjectEventsByNameTest.cpp.

#include "EventsByNameTest.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Values/Context.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/EventsByName.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/EventsByNameTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace EventsByNameData;

    namespace {

        /// What a raw invoker of the tests saw
        struct Seen {
            int32_t calls = 0;
            int32_t lastCount = 0;
            float lastRatio = 0.0f;
        };

        void RecordMoved(void* instance, const void* event) {
            auto* seen = static_cast<Seen*>(instance);
            const auto* moved = static_cast<const EbnMoved*>(event);
            ++seen->calls;
            seen->lastCount = moved->count;
            seen->lastRatio = moved->ratio;
        }

        void CountPing(void* instance, const void* /*event*/) {
            ++static_cast<Seen*>(instance)->calls;
        }

        /// The reader of the fields of an event: the attributes of the root, as a config is read
        void LoadFields(XmlDeserializer& reader, StringView xml) {
            ASSERT_TRUE(reader.LoadFromString(xml)) << String(xml).c_str();
        }

        /// Sets its flag when the callable that holds it is destroyed: a handler that captures one shows when its function goes
        class LifeFlag {
        public:
            explicit LifeFlag(bool& destroyed) : _destroyed(&destroyed) {}
            LifeFlag(LifeFlag&& other) noexcept : _destroyed(std::exchange(other._destroyed, nullptr)) {}
            LifeFlag(const LifeFlag&) = delete;
            LifeFlag& operator=(const LifeFlag&) = delete;
            LifeFlag& operator=(LifeFlag&&) = delete;

            ~LifeFlag() {
                if (_destroyed != nullptr) {
                    *_destroyed = true;
                }
            }

        private:
            bool* _destroyed;
        };

        /// A plain subscriber that writes its id into a shared log when it hears an `EbnPing`
        class PingLogger : public SubscriptionHolder {
        public:
            PingLogger(int32_t id, Vector<int32_t>& log) : _id(id), _log(&log) {
                Subscribe<EbnPing, &PingLogger::OnPing>(this);
            }

        private:
            void OnPing() {
                _log->push_back(_id);
            }

            int32_t _id;
            Vector<int32_t>* _log;
        };

        size_t PoolStrings() {
            return PoolString::GetStats().stringCount;
        }

        class EventsByNameTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnMoved>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnPing>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnSealed>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnTagged>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnPlain>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnObject>()));
            }

            const EventOps& OpsOf(StringView name) const {
                const TypeInfo& info = Require(registry.Find(name));
                return Require(info.events);
            }

            TypeRegistry registry;
        };

    }  // namespace

    TEST_F(EventsByNameTest, OnlyAnEventWithADispatchChannelHasTheHook) {
        EXPECT_NE(MakeTypeInfo<EbnMoved>().events, nullptr);
        EXPECT_NE(MakeTypeInfo<EbnPing>().events, nullptr);
        EXPECT_NE(MakeTypeInfo<EbnSealed>().events, nullptr);
        EXPECT_EQ(MakeTypeInfo<EbnPlain>().events, nullptr);
        EXPECT_EQ(MakeTypeInfo<EbnObject>().events, nullptr);
    }

    TEST_F(EventsByNameTest, OnlyAnEventThatDeclaresTheFlagMayBeEmittedByAClient) {
        EXPECT_TRUE(MakeTypeInfo<EbnOpen>().events->clientEmit);
        EXPECT_TRUE(MakeTypeInfo<EbnOpenPing>().events->clientEmit);
        EXPECT_FALSE(MakeTypeInfo<EbnMoved>().events->clientEmit);
        EXPECT_FALSE(MakeTypeInfo<EbnPing>().events->clientEmit);
        EXPECT_FALSE(MakeTypeInfo<EbnOptedOut>().events->clientEmit);
        EXPECT_EQ(MakeTypeInfo<EbnPlain>().events, nullptr);
    }

    TEST_F(EventsByNameTest, AnEventWithNoDefaultConstructorCanBeSubscribedToButNotMade) {
        const EventOps& ops = OpsOf("EbnSealed");
        EXPECT_NE(ops.connect, nullptr);
        EXPECT_EQ(ops.emitFrom, nullptr);
        EXPECT_EQ(ops.enqueueFrom, nullptr);
    }

    TEST_F(EventsByNameTest, ConnectReachesTheEmitAndEndsWithTheConnection) {
        Seen seen;
        EventConnection connection = OpsOf("EbnMoved").connect(&seen, &RecordMoved);

        EbnMoved::Emit(7, 0.5f);
        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(seen.lastCount, 7);
        EXPECT_FLOAT_EQ(seen.lastRatio, 0.5f);

        connection.Reset();
        EbnMoved::Emit(8, 1.0f);
        EXPECT_EQ(seen.calls, 1);
    }

    TEST_F(EventsByNameTest, EmitFromReadsTheFieldsAndDeliversAtOnce) {
        Seen seen;
        const EventConnection connection = OpsOf("EbnMoved").connect(&seen, &RecordMoved);

        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="12" ratio="2.5"/>)");
        EXPECT_TRUE(OpsOf("EbnMoved").emitFrom(reader));
        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(seen.lastCount, 12);
        EXPECT_FLOAT_EQ(seen.lastRatio, 2.5f);
    }

    TEST_F(EventsByNameTest, AFieldlessEventIsMadeFromAnEmptyReader) {
        Seen seen;
        const EventConnection connection = OpsOf("EbnPing").connect(&seen, &CountPing);

        XmlDeserializer reader;
        LoadFields(reader, "<root/>");
        EXPECT_TRUE(OpsOf("EbnPing").emitFrom(reader));
        EXPECT_EQ(seen.calls, 1);
    }

    TEST_F(EventsByNameTest, EnqueueFromWaitsForTheUpdate) {
        Seen seen;
        const EventConnection connection = OpsOf("EbnMoved").connect(&seen, &RecordMoved);

        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="3" ratio="1"/>)");
        EXPECT_TRUE(OpsOf("EbnMoved").enqueueFrom(reader));
        EXPECT_EQ(seen.calls, 0);

        EbnMoved::Update();
        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(seen.lastCount, 3);
    }

    TEST_F(EventsByNameTest, AReaderWithAnErrorDeliversNothing) {
        Seen seen;
        const EventConnection connection = OpsOf("EbnMoved").connect(&seen, &RecordMoved);
        const EventOps& ops = OpsOf("EbnMoved");

        XmlDeserializer unknownKey;
        const StrictReading strictUnknownKey(unknownKey);
        LoadFields(unknownKey, R"(<root count="1" ratoi="2"/>)");
        EXPECT_FALSE(ops.emitFrom(unknownKey));
        EXPECT_TRUE(unknownKey.HasErrors());

        XmlDeserializer wrongType;
        const StrictReading strictWrongType(wrongType);
        LoadFields(wrongType, R"(<root count="many"/>)");
        EXPECT_FALSE(ops.enqueueFrom(wrongType));

        EbnMoved::Update();
        EXPECT_EQ(seen.calls, 0);
    }

    TEST_F(EventsByNameTest, ADifferentReaderKindReadsTheSameEvent) {
        Seen seen;
        const EventConnection connection = OpsOf("EbnMoved").connect(&seen, &RecordMoved);

        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(R"({"count": 4, "ratio": 0.25})"));
        EXPECT_TRUE(OpsOf("EbnMoved").emitFrom(reader));
        EXPECT_EQ(seen.lastCount, 4);
    }

    // -------------------------------------------------------------------------
    // EventSubscriptions
    // -------------------------------------------------------------------------

    TEST_F(EventsByNameTest, ASubscriberOfTheGlobalRegistryGetsTheEventAndItsFields) {
        EventSubscriptions subscriptions;
        float seenDelta = 0.0f;
        String saved;
        ASSERT_TRUE(subscriptions
                        .Subscribe("SceneUpdateEvent",
                                   [&](const EventView& view) {
                                       const auto* event = view.As<SceneEvents::SceneUpdateEvent>();
                                       seenDelta = event != nullptr ? event->deltaTime : -1.0f;
                                       EXPECT_EQ(view.As<SceneEvents::SceneFixedUpdateEvent>(), nullptr);
                                       XmlSerializer writer;
                                       writer.BeginObject("event");
                                       view.Save(writer);
                                       writer.EndObject();
                                       saved = writer.SaveToString();
                                   })
                        .has_value());

        SceneEvents::SceneUpdateEvent::Emit(0.25f);

        EXPECT_FLOAT_EQ(seenDelta, 0.25f);
        EXPECT_NE(saved.find("deltaTime=\"0.25\""), String::npos) << saved.c_str();
    }

    TEST_F(EventsByNameTest, TheFieldsOfAnActionAreReadByTheirOffsetsFromADeliveryByName) {
        ContextDecl declaration;
        ASSERT_TRUE(declaration.Add("event", "ActionEvent").has_value());
        const SlotRef action = Require(LinkSlot(declaration, "event.action", DescribeType<PoolString>()));
        const SlotRef value = Require(LinkSlot(declaration, "event.value", DescribeType<PoolString>()));
        PoolString seenAction;
        PoolString seenValue;
        EventSubscriptions subscriptions;
        ASSERT_TRUE(subscriptions
                        .Subscribe("ActionEvent",
                                   [&](const EventView& view) {
                                       const auto* bytes = static_cast<const char*>(view.Address());
                                       seenAction = *reinterpret_cast<const PoolString*>(bytes + action.offset);
                                       seenValue = *reinterpret_cast<const PoolString*>(bytes + value.offset);
                                   })
                        .has_value());

        InputEvents::ActionEvent::Emit("ebn-action"_intern, "ebn-value"_intern);

        EXPECT_EQ(seenAction, "ebn-action"_intern);
        EXPECT_EQ(seenValue, "ebn-value"_intern);
    }

    TEST_F(EventsByNameTest, EveryGlobalSubscriptionIsLive) {
        EventSubscriptions subscriptions;
        ASSERT_TRUE(subscriptions.Subscribe("SceneUpdateEvent", [](const EventView&) {}).has_value());
        ASSERT_TRUE(subscriptions.Subscribe("SceneUpdateEvent", [](const EventView&) {}).has_value());

        EXPECT_EQ(subscriptions.Count(), 2U);
        EXPECT_EQ(subscriptions.LiveCount(), 2U);
        subscriptions.UnsubscribeAll();
        EXPECT_EQ(subscriptions.LiveCount(), 0U);
    }

    TEST_F(EventsByNameTest, TwoHoldersAndAPlainSubscriberAllGetTheEvent) {
        EventSubscriptions first;
        EventSubscriptions second;
        int32_t firstCalls = 0;
        int32_t secondCalls = 0;
        ASSERT_TRUE(first.Subscribe("EbnPing", [&](const EventView&) { ++firstCalls; }, registry).has_value());
        ASSERT_TRUE(second.Subscribe("EbnPing", [&](const EventView&) { ++secondCalls; }, registry).has_value());

        EbnPing::Emit();

        EXPECT_EQ(firstCalls, 1);
        EXPECT_EQ(secondCalls, 1);
    }

    TEST_F(EventsByNameTest, UnsubscribeAllAndTheDestructorEndTheSubscriptions) {
        int32_t calls = 0;
        {
            EventSubscriptions subscriptions;
            ASSERT_TRUE(subscriptions.Subscribe("EbnPing", [&](const EventView&) { ++calls; }, registry).has_value());
            ASSERT_TRUE(subscriptions.Subscribe("EbnMoved", [&](const EventView&) { ++calls; }, registry).has_value());
            EXPECT_EQ(subscriptions.Count(), 2u);

            subscriptions.UnsubscribeAll();
            EXPECT_EQ(subscriptions.Count(), 0u);
            EbnPing::Emit();
            EXPECT_EQ(calls, 0);

            ASSERT_TRUE(subscriptions.Subscribe("EbnPing", [&](const EventView&) { ++calls; }, registry).has_value());
            EbnPing::Emit();
            EXPECT_EQ(calls, 1);
        }
        EbnPing::Emit();
        EbnMoved::Emit(1, 1.0f);
        EXPECT_EQ(calls, 1);
    }

    TEST_F(EventsByNameTest, AHandlerMayDropItsOwnHolderAndTheFunctionLivesUntilItReturns) {
        EventSubscriptions subscriptions;
        bool destroyed = false;
        bool aliveAfterUnsubscribe = false;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            "EbnPing",
                            [&subscriptions, &destroyed, &aliveAfterUnsubscribe, &calls, flag = LifeFlag(destroyed)](const EventView&) {
                                ++calls;
                                subscriptions.UnsubscribeAll();
                                aliveAfterUnsubscribe = !destroyed;
                            },
                            registry)
                        .has_value());

        EbnPing::Emit();

        EXPECT_TRUE(aliveAfterUnsubscribe);
        EXPECT_TRUE(destroyed);
        EbnPing::Emit();
        EXPECT_EQ(calls, 1);
    }

    TEST_F(EventsByNameTest, AHandlerMayDestroyTheHolderThatOwnsIt) {
        auto subscriptions = MakeUnique<EventSubscriptions>();
        bool destroyed = false;
        bool aliveAfterDestroy = false;
        int32_t others = 0;
        EventSubscriptions bystander;
        ASSERT_TRUE(bystander.Subscribe("EbnPing", [&](const EventView&) { ++others; }, registry).has_value());
        ASSERT_TRUE(subscriptions
                        ->Subscribe(
                            "EbnPing",
                            [&subscriptions, &destroyed, &aliveAfterDestroy, flag = LifeFlag(destroyed)](const EventView&) {
                                subscriptions.reset();
                                aliveAfterDestroy = !destroyed;
                            },
                            registry)
                        .has_value());

        EbnPing::Emit();

        EXPECT_TRUE(aliveAfterDestroy);
        EXPECT_TRUE(destroyed);
        EXPECT_EQ(others, 1);
        EbnPing::Emit();
        EXPECT_EQ(others, 2);
    }

    TEST_F(EventsByNameTest, AHandlerThatEmitsItsOwnEventIsNotDestroyedByTheInnerReturn) {
        EventSubscriptions subscriptions;
        bool destroyed = false;
        int32_t depth = 0;
        bool aliveAtTheEnd = false;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            "EbnPing",
                            [&subscriptions, &destroyed, &depth, &aliveAtTheEnd, flag = LifeFlag(destroyed)](const EventView&) {
                                if (++depth == 1) {
                                    subscriptions.UnsubscribeAll();
                                    EbnPing::Emit();  // the connection is gone: the nested emit does not reach this handler
                                }
                                aliveAtTheEnd = !destroyed;
                            },
                            registry)
                        .has_value());

        EbnPing::Emit();

        EXPECT_EQ(depth, 1);
        EXPECT_TRUE(aliveAtTheEnd);
        EXPECT_TRUE(destroyed);
    }

    TEST_F(EventsByNameTest, ASubscriptionMadeInsideAHandlerIsCalledFromTheNextEmit) {
        EventSubscriptions subscriptions;
        EventSubscriptions later;
        int32_t laterCalls = 0;
        bool subscribed = false;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            "EbnPing",
                            [&](const EventView&) {
                                if (!subscribed) {
                                    subscribed = true;
                                    EXPECT_TRUE(later.Subscribe("EbnPing", [&](const EventView&) { ++laterCalls; }, registry).has_value());
                                }
                            },
                            registry)
                        .has_value());

        EbnPing::Emit();
        EXPECT_EQ(laterCalls, 0);
        EbnPing::Emit();
        EXPECT_EQ(laterCalls, 1);
    }

    TEST_F(EventsByNameTest, ASubscribeRefusesWhatIsNoEventWithAChannel) {
        EventSubscriptions subscriptions;
        const auto handler = [](const EventView&) {};

        const auto unknown = subscriptions.Subscribe("NoSuchEvent", handler, registry);
        ASSERT_FALSE(unknown.has_value());
        EXPECT_EQ(unknown.error().status, EventByNameStatus::unknown_event);

        for (const StringView name : {StringView("EbnPlain"), StringView("EbnObject")}) {
            const auto refused = subscriptions.Subscribe(name, handler, registry);
            ASSERT_FALSE(refused.has_value()) << String(name).c_str();
            EXPECT_EQ(refused.error().status, EventByNameStatus::not_dispatchable);
        }
        EXPECT_EQ(subscriptions.Count(), 0u);
    }

    // -------------------------------------------------------------------------
    // EmitByName and EnqueueByName
    // -------------------------------------------------------------------------

    TEST_F(EventsByNameTest, EmitByNameReachesByNameAndPlainSubscribers) {
        struct PlainListener : SubscriptionHolder {
            using SubscriptionHolder::Subscribe;
            void OnMoved(const EbnMoved& event) {
                count = event.count;
            }
            int32_t count = 0;
        };
        PlainListener plain;
        plain.Subscribe<EbnMoved, &PlainListener::OnMoved>(&plain);
        EventSubscriptions subscriptions;
        int32_t byNameCount = 0;
        ASSERT_TRUE(subscriptions.Subscribe("EbnMoved", [&](const EventView& view) { byNameCount = Require(view.As<EbnMoved>()).count; }, registry).has_value());

        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="9" ratio="1.5"/>)");
        const auto emitted = EmitByName("EbnMoved", reader, {}, registry);

        ASSERT_TRUE(emitted.has_value()) << emitted.error().message.c_str();
        EXPECT_EQ(plain.count, 9);
        EXPECT_EQ(byNameCount, 9);
    }

    TEST_F(EventsByNameTest, EnqueueByNameDeliversAtTheUpdateAndNotBefore) {
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe("EbnMoved", [&](const EventView&) { ++calls; }, registry).has_value());

        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="2" ratio="1"/>)");
        ASSERT_TRUE(EnqueueByName("EbnMoved", reader, {}, registry).has_value());
        EXPECT_EQ(calls, 0);

        EbnMoved::Update();
        EXPECT_EQ(calls, 1);
    }

    TEST_F(EventsByNameTest, EveryRefusalChangesNothingAndInternsNothing) {
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        for (const StringView name : {"EbnMoved", "EbnSealed", "EbnTagged"}) {
            ASSERT_TRUE(subscriptions.Subscribe(name, [&](const EventView&) { ++calls; }, registry).has_value());
        }
        const String fresh = FreshText("ebn_client_text");
        const String unknownName(10000, 'x');
        const size_t poolBefore = PoolStrings();

        struct Case {
            StringView name;
            String xml;
            EventByNameStatus status;
        };
        const Vector<Case> cases = {
            {unknownName, "<root/>", EventByNameStatus::unknown_event},
            {"EbnPlain", "<root value=\"1\"/>", EventByNameStatus::not_dispatchable},
            {"EbnSealed", "<root code=\"1\"/>", EventByNameStatus::not_emittable},
            {"EbnMoved", "<root count=\"many\"/>", EventByNameStatus::bad_fields},
            {"EbnMoved", "<root count=\"1\" ratoi=\"1\"/>", EventByNameStatus::bad_fields},
            {"EbnTagged", Format("<root tag=\"{}\" code=\"1\"/>", fresh), EventByNameStatus::interning},
        };
        for (const Case& refused : cases) {
            for (const bool enqueue : {false, true}) {
                XmlDeserializer reader;
                LoadFields(reader, refused.xml);
                const auto outcome = enqueue ? EnqueueByName(refused.name, reader, {}, registry) : EmitByName(refused.name, reader, {}, registry);
                ASSERT_FALSE(outcome.has_value()) << String(refused.xml).c_str();
                EXPECT_EQ(outcome.error().status, refused.status) << outcome.error().message.c_str();
                EXPECT_LT(outcome.error().message.size(), 300u);
            }
        }

        EbnMoved::Update();
        EbnTagged::Update();
        EXPECT_EQ(calls, 0);
        EXPECT_EQ(PoolStrings(), poolBefore);
        EXPECT_FALSE(PoolString::Find(fresh).has_value());
    }

    TEST_F(EventsByNameTest, ABadFieldIsNamedInTheMessageAndTheReaderKeepsItsErrors) {
        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="many" ratio="1"/>)");
        const auto refused = EmitByName("EbnMoved", reader, {}, registry);
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().message.find("count"), String::npos) << refused.error().message.c_str();
        EXPECT_TRUE(reader.HasErrors());
        EXPECT_FALSE(reader.IsStrictValues());
        EXPECT_EQ(reader.GetDiagnostics(), DiagnosticsMode::Off);
    }

    TEST_F(EventsByNameTest, ALongUnknownNameIsCutInTheMessage) {
        XmlDeserializer reader;
        LoadFields(reader, "<root/>");
        const String name(10000, 'y');
        const auto refused = EmitByName(name, reader, {}, registry);
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error().status, EventByNameStatus::unknown_event);
        EXPECT_LT(refused.error().message.size(), 200u);
    }

    TEST_F(EventsByNameTest, APoolStringFieldIsReadWhenTheCallerAllowsIt) {
        EventSubscriptions subscriptions;
        PoolString seen;
        ASSERT_TRUE(subscriptions.Subscribe("EbnTagged", [&](const EventView& view) { seen = Require(view.As<EbnTagged>()).tag; }, registry).has_value());
        const String fresh = FreshText("ebn_allowed_text");
        XmlDeserializer reader;
        LoadFields(reader, Format("<root tag=\"{}\"/>", fresh));

        EXPECT_FALSE(EmitByName("EbnTagged", reader, {}, registry).has_value());
        EXPECT_FALSE(PoolString::Find(fresh).has_value());

        XmlDeserializer allowed;
        LoadFields(allowed, Format("<root tag=\"{}\"/>", fresh));
        ASSERT_TRUE(EmitByName("EbnTagged", allowed, EmitOptions{.allowInterning = true}, registry).has_value());
        EXPECT_EQ(seen.ToStringView(), StringView(fresh));
        EXPECT_TRUE(PoolString::Find(fresh).has_value());
    }

    // -------------------------------------------------------------------------
    // Order and the steady frame
    // -------------------------------------------------------------------------

    TEST_F(EventsByNameTest, AByNameSubscriberIsOrderedAmongPlainOnesByTheChannelsRule) {
        Vector<int32_t> log;
        const PingLogger first(1, log);
        EventSubscriptions subscriptions;
        ASSERT_TRUE(subscriptions.Subscribe("EbnPing", [&](const EventView&) { log.push_back(2); }, registry).has_value());
        const PingLogger third(3, log);

        EbnPing::Emit();

        EXPECT_EQ(log, (Vector<int32_t>{3, 2, 1}));
    }

    // The reader is made outside the counted block and read again by each call: what a reader allocates by its own rule is not the facade's
    TEST_F(EventsByNameTest, AnEmitByNameOfNumberFieldsAllocatesNothingAfterTheFirst) {
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe("EbnMoved", [&](const EventView&) { ++calls; }, registry).has_value());
        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="3" ratio="1"/>)");
        ASSERT_TRUE(EmitByName("EbnMoved", reader, {}, registry).has_value());
        ASSERT_TRUE(EnqueueByName("EbnMoved", reader, {}, registry).has_value());
        EbnMoved::Update();

        ExpectNoAllocations([&] {
            EXPECT_TRUE(EmitByName("EbnMoved", reader, {}, registry).has_value());
            EXPECT_TRUE(EnqueueByName("EbnMoved", reader, {}, registry).has_value());
            EbnMoved::Update();
            EbnMoved::Emit(1, 1.0f);
        });
        EXPECT_EQ(calls, 5);
    }

}  // namespace BECore::Tests
