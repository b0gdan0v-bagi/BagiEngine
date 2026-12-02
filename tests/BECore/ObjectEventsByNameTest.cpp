// The event members of a class: what the type registry knows of them (`TypeInfo::eventFields`, `TypeRegistry::FindEvent`) and the by-name
// subscribe and emit of an object's event (`EventSubscriptions::Subscribe(TypedRef, ...)`, `EmitByName(TypedRef, ...)`; Reflection/ObjectEvent.h).

#include "ObjectEventsByNameTest.h"

#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/AllocCheck.h>
#include <Common/DestroyTally.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/EventsByName.h>
#include <Generated/ObjectEventsByNameTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ObjectEventsData;

    namespace {

        /// What a raw invoker of the tests saw
        struct Seen {
            int32_t calls = 0;
            int32_t lastCount = 0;
            float lastRatio = 0.0f;
        };

        void RecordAmount(void* instance, const void* event) {
            auto* seen = static_cast<Seen*>(instance);
            const auto* amount = static_cast<const OebAmount*>(event);
            ++seen->calls;
            seen->lastCount = amount->count;
            seen->lastRatio = amount->ratio;
        }

        void CountCall(void* instance, const void* /*event*/) {
            ++static_cast<Seen*>(instance)->calls;
        }

        void LoadFields(XmlDeserializer& reader, StringView xml) {
            ASSERT_TRUE(reader.LoadFromString(xml)) << String(xml).c_str();
        }

        size_t PoolStrings() {
            return PoolString::GetStats().stringCount;
        }

        /// A registry of its own with every test type, the parents named by hand
        class ObjectEventsByNameTest : public ::testing::Test {
        protected:
            void SetUp() override {
                registry.Register(MakeTypeInfo<OebAmount, void>());
                registry.Register(MakeTypeInfo<OebNothing, void>());
                registry.Register(MakeTypeInfo<OebSealed, void>());
                registry.Register(MakeTypeInfo<OebRecord, void>());
                registry.Register(MakeTypeInfo<OebButton, void>());
                registry.Register(MakeTypeInfo<OebToggle, OebButton>());
                registry.Register(MakeTypeInfo<OebShifted, OebToggle>());
                registry.Register(MakeTypeInfo<OebStrict, void>());
                registry.Register(MakeTypeInfo<OebPlain, void>());
                registry.Register(MakeTypeInfo<OebTagged, void>());
                registry.Register(MakeTypeInfo<OebLabel, void>());  // its `OebUnlisted` payload is left out on purpose
                registry.Register(MakeTypeInfo<OebOpen, void>());
                registry.Register(MakeTypeInfo<OebOpenPing, void>());
                registry.Register(MakeTypeInfo<OebOptedOut, void>());
                registry.Register(MakeTypeInfo<OebDoor, void>());
                registry.Register(MakeTypeInfo<OebSwing, OebDoor>());
                registry.Register(MakeTypeInfo<OebFrame, void>());
                registry.Register(MakeTypeInfo<OebPanel, void>());  // its `OebUnlisted` field is left out on purpose
                registry.Register(MakeTypeInfo<OebFancyPanel, OebPanel>());
            }

            template <typename T>
            TypedRef Ref(T& object) const {
                const TypedRef ref = TypedRef::Of(object, registry);
                EXPECT_TRUE(ref);
                return ref;
            }

            const TypeInfo& Get(StringView name) const {
                const TypeInfo* info = registry.Find(name);
                EXPECT_NE(info, nullptr) << String(name).c_str();
                return info != nullptr ? *info : MakeTypeInfo<OebPlain, void>();
            }

            /// The member's channel in @p object, found the way a by-name caller finds it
            ObjectEventChannel* ChannelOf(const TypeInfo& type, StringView event, void* object) const {
                const EventFieldRef ref = registry.FindEvent(type, event);
                if (!ref) {
                    return nullptr;
                }
                return ref.event->channel(static_cast<char*>(object) + ref.offset);
            }

            TypeRegistry registry;
        };

    }  // namespace

    TEST_F(ObjectEventsByNameTest, ATypeListsItsOwnEventMembersInDeclarationOrderUnderTheirFileNames) {
        const TypeInfo& button = Get("OebButton");

        ASSERT_EQ(button.eventFields.size(), 2U);
        EXPECT_EQ(button.eventFields[0].name, "clicked");
        EXPECT_EQ(button.eventFields[1].name, "hovered");
        EXPECT_EQ(button.eventFields[0].payload, OebAmount::GetStaticTypeMeta().typeHash);
        EXPECT_EQ(button.eventFields[1].payload, OebNothing::GetStaticTypeMeta().typeHash);
        EXPECT_NE(registry.Find(button.eventFields[0].payload), nullptr) << "the hash resolves in the registry";
    }

    TEST_F(ObjectEventsByNameTest, ADerivedTypeListsOnlyItsOwnMembersAndAClassWithNoneHasNone) {
        const TypeInfo& toggle = Get("OebToggle");
        ASSERT_EQ(toggle.eventFields.size(), 1U);
        EXPECT_EQ(toggle.eventFields[0].name, "toggled");
        EXPECT_EQ(toggle.eventFields[0].payload, OebRecord::GetStaticTypeMeta().typeHash) << "a `BE_CLASS` is a payload too";

        EXPECT_TRUE(Get("OebPlain").eventFields.empty());
        EXPECT_TRUE(Get("OebAmount").eventFields.empty());
    }

    TEST_F(ObjectEventsByNameTest, FindEventSearchesTheParentChainWithTheOffsetOfTheOwnersSubobject) {
        OebShifted shifted;
        const TypeInfo& type = Get("OebShifted");

        const EventFieldRef own = registry.FindEvent(Get("OebToggle"), "toggled");
        ASSERT_TRUE(own);
        EXPECT_EQ(own.owner, &Get("OebToggle"));
        EXPECT_EQ(own.offset, 0U);

        const EventFieldRef inherited = registry.FindEvent(type, "clicked");
        ASSERT_TRUE(inherited);
        EXPECT_EQ(inherited.owner, &Get("OebButton"));
        EXPECT_GT(inherited.offset, 0U) << "a plain base comes first, so the reflected parent is not at the start";
        EXPECT_EQ(ChannelOf(type, "clicked", &shifted), &shifted._clicked.Channel());
        EXPECT_EQ(ChannelOf(type, "hovered", &shifted), &shifted.hovered.Channel());
        EXPECT_EQ(ChannelOf(type, "toggled", &shifted), &shifted._toggled.Channel());
    }

    TEST_F(ObjectEventsByNameTest, FindEventAnswersEmptyForANameThatIsNotThere) {
        const TypeInfo& button = Get("OebButton");

        EXPECT_FALSE(registry.FindEvent(button, "toggled")) << "a child's member is not the parent's";
        EXPECT_FALSE(registry.FindEvent(button, "_clicked")) << "the name is the file name, without the underscore";
        EXPECT_FALSE(registry.FindEvent(button, ""));
        EXPECT_FALSE(registry.FindEvent(Get("OebPlain"), "clicked"));
    }

    TEST_F(ObjectEventsByNameTest, EmitFromDeliversAPayloadReadFromTheReaderToTheMembersListeners) {
        OebButton button;
        Seen seen;
        ObjectEventLink link;
        const EventFieldRef ref = registry.FindEvent(Get("OebButton"), "clicked");
        ASSERT_TRUE(ref);
        ObjectEventChannel& channel = *ref.event->channel(&button);
        channel.Connect(link, &seen, &RecordAmount);

        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="12" ratio="2.5"/>)");
        ASSERT_NE(ref.event->emitFrom, nullptr);
        EXPECT_TRUE(ref.event->emitFrom(channel, Require(registry.Find(ref.event->payload)), reader));

        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(seen.lastCount, 12);
        EXPECT_FLOAT_EQ(seen.lastRatio, 2.5f);
    }

    TEST_F(ObjectEventsByNameTest, EmitFromMakesAFieldlessPayloadFromAnEmptyReader) {
        OebButton button;
        Seen seen;
        ObjectEventLink link;
        const EventFieldRef ref = registry.FindEvent(Get("OebButton"), "hovered");
        ASSERT_TRUE(ref);
        ref.event->channel(&button)->Connect(link, &seen, &CountCall);

        XmlDeserializer reader;
        LoadFields(reader, "<root/>");
        EXPECT_TRUE(ref.event->emitFrom(*ref.event->channel(&button), Require(registry.Find(ref.event->payload)), reader));

        EXPECT_EQ(seen.calls, 1);
    }

    TEST_F(ObjectEventsByNameTest, EmitFromDeliversNothingWhenTheReaderHoldsAnError) {
        OebButton button;
        Seen seen;
        ObjectEventLink link;
        const EventFieldRef ref = registry.FindEvent(Get("OebButton"), "clicked");
        ASSERT_TRUE(ref);
        ObjectEventChannel& channel = *ref.event->channel(&button);
        channel.Connect(link, &seen, &RecordAmount);
        const TypeInfo& payload = Require(registry.Find(ref.event->payload));

        XmlDeserializer unknownKey;
        const StrictReading strictUnknownKey(unknownKey);
        LoadFields(unknownKey, R"(<root count="1" ratoi="2"/>)");
        EXPECT_FALSE(ref.event->emitFrom(channel, payload, unknownKey));
        EXPECT_TRUE(unknownKey.HasErrors());

        XmlDeserializer wrongType;
        const StrictReading strictWrongType(wrongType);
        LoadFields(wrongType, R"(<root count="many"/>)");
        EXPECT_FALSE(ref.event->emitFrom(channel, payload, wrongType));

        EXPECT_EQ(seen.calls, 0);
    }

    TEST_F(ObjectEventsByNameTest, APayloadWithNoDefaultConstructorHasNoEmitFrom) {
        const TypeInfo& strict = Get("OebStrict");

        ASSERT_EQ(strict.eventFields.size(), 1U);
        EXPECT_EQ(strict.eventFields[0].emitFrom, nullptr);
        EXPECT_NE(strict.eventFields[0].channel, nullptr) << "it can still be subscribed to";
    }

    TEST_F(ObjectEventsByNameTest, AnEmitOfTheMemberReachesTheListenerTheChannelThunkFound) {
        OebToggle toggle;
        Seen seen;
        ObjectEventLink link;
        ChannelOf(Get("OebToggle"), "clicked", &toggle)->Connect(link, &seen, &RecordAmount);

        toggle._clicked.Emit(OebAmount{.count = 7, .ratio = 0.5f});

        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(seen.lastCount, 7);
    }

    // -------------------------------------------------------------------------
    // EventSubscriptions::Subscribe and EmitByName of an object's event
    // -------------------------------------------------------------------------

    TEST_F(ObjectEventsByNameTest, ASubscriberOfAMemberGetsEveryEmitWithTheViewOfThePayload) {
        OebButton button;
        OebButton other;
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        int32_t seenCount = 0;
        String saved;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            Ref(button), "clicked",
                            [&](const EventView& view) {
                                ++calls;
                                const OebAmount* amount = view.As<OebAmount>();
                                seenCount = amount != nullptr ? amount->count : -1;
                                EXPECT_EQ(view.As<OebNothing>(), nullptr);
                                XmlSerializer writer;
                                writer.BeginObject("event");
                                view.Save(writer);
                                writer.EndObject();
                                saved = writer.SaveToString();
                            },
                            registry)
                        .has_value());

        button._clicked.Emit(OebAmount{.count = 5, .ratio = 0.5f});
        other._clicked.Emit(OebAmount{.count = 9, .ratio = 0.0f});
        button.hovered.Emit(OebNothing{});

        EXPECT_EQ(calls, 1) << "another object and another member are not this subscription";
        EXPECT_EQ(seenCount, 5);
        EXPECT_NE(saved.find("count=\"5\""), String::npos) << saved.c_str();
    }

    TEST_F(ObjectEventsByNameTest, AnEventOfTheParentIsFoundThroughTheDerivedObjectsRefAlsoWhenTheParentIsNotAtTheStart) {
        OebShifted shifted;
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(shifted), "clicked", [&](const EventView&) { ++calls; }, registry).has_value());
        ASSERT_TRUE(subscriptions.Subscribe(Ref(shifted), "toggled", [&](const EventView&) { calls += 10; }, registry).has_value());

        shifted._clicked.Emit(OebAmount{});
        shifted._toggled.Emit(OebRecord{});

        EXPECT_EQ(calls, 11);
    }

    TEST_F(ObjectEventsByNameTest, EmitByNameReachesByNameSubscribersAndRawListenersAlike) {
        OebButton button;
        OebButton other;
        EventSubscriptions subscriptions;
        int32_t byNameCount = 0;
        int32_t otherCalls = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "clicked", [&](const EventView& view) { byNameCount = Require(view.As<OebAmount>()).count; }, registry).has_value());
        ASSERT_TRUE(subscriptions.Subscribe(Ref(other), "clicked", [&](const EventView&) { ++otherCalls; }, registry).has_value());
        Seen raw;
        ObjectEventLink link;
        button._clicked.Channel().Connect(link, &raw, &RecordAmount);

        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="9" ratio="1.5"/>)");
        const auto emitted = EmitByName(Ref(button), "clicked", reader, {}, registry);

        ASSERT_TRUE(emitted.has_value()) << emitted.error().message.c_str();
        EXPECT_EQ(byNameCount, 9);
        EXPECT_EQ(raw.calls, 1);
        EXPECT_EQ(raw.lastCount, 9);
        EXPECT_EQ(otherCalls, 0);
    }

    TEST_F(ObjectEventsByNameTest, EmitByNameMakesAFieldlessAndAClassPayload) {
        OebToggle toggle;
        EventSubscriptions subscriptions;
        int32_t hovered = 0;
        int32_t id = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(toggle), "hovered", [&](const EventView&) { ++hovered; }, registry).has_value());
        ASSERT_TRUE(subscriptions.Subscribe(Ref(toggle), "toggled", [&](const EventView& view) { id = Require(view.As<OebRecord>()).id; }, registry).has_value());

        XmlDeserializer none;
        LoadFields(none, "<root/>");
        ASSERT_TRUE(EmitByName(Ref(toggle), "hovered", none, {}, registry).has_value());
        XmlDeserializer record;
        LoadFields(record, R"(<root id="4"/>)");
        ASSERT_TRUE(EmitByName(Ref(toggle), "toggled", record, {}, registry).has_value());

        EXPECT_EQ(hovered, 1);
        EXPECT_EQ(id, 4);
    }

    TEST_F(ObjectEventsByNameTest, ASubscribeRefusesWhatHasNoMemberToReach) {
        OebButton button;
        OebLabel label;
        EventSubscriptions subscriptions;
        const auto handler = [](const EventView&) {};

        const auto empty = subscriptions.Subscribe(TypedRef{}, "clicked", handler, registry);
        ASSERT_FALSE(empty.has_value());
        EXPECT_EQ(empty.error().status, EventByNameStatus::no_object);

        TypedRef constRef = Ref(button);
        constRef.isConst = true;
        const auto constant = subscriptions.Subscribe(constRef, "clicked", handler, registry);
        ASSERT_FALSE(constant.has_value());
        EXPECT_EQ(constant.error().status, EventByNameStatus::const_object);

        for (const StringView name : {StringView("nothing"), StringView("_clicked"), StringView("")}) {
            const auto unknown = subscriptions.Subscribe(Ref(button), name, handler, registry);
            ASSERT_FALSE(unknown.has_value()) << String(name).c_str();
            EXPECT_EQ(unknown.error().status, EventByNameStatus::unknown_event);
        }
        const auto unlisted = subscriptions.Subscribe(Ref(label), "lost", handler, registry);
        ASSERT_FALSE(unlisted.has_value());
        EXPECT_EQ(unlisted.error().status, EventByNameStatus::unknown_event) << "the payload type is not registered";
        EXPECT_EQ(subscriptions.Count(), 0U);
        EXPECT_EQ(button._clicked.Channel().ListenerCount(), 0U);
    }

    TEST_F(ObjectEventsByNameTest, EveryRefusalOfAnEmitChangesNothingAndInternsNothing) {
        OebButton button;
        OebStrict strict;
        OebLabel label;
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "clicked", [&](const EventView&) { ++calls; }, registry).has_value());
        ASSERT_TRUE(subscriptions.Subscribe(Ref(strict), "sealed", [&](const EventView&) { ++calls; }, registry).has_value());
        ASSERT_TRUE(subscriptions.Subscribe(Ref(label), "tagged", [&](const EventView&) { ++calls; }, registry).has_value());
        const String fresh = FreshText("oeb_client_text");
        const String longName(10000, 'x');
        TypedRef constRef = Ref(button);
        constRef.isConst = true;
        const size_t poolBefore = PoolStrings();

        struct Case {
            TypedRef object;
            StringView event;
            String xml;
            EventByNameStatus status;
        };
        const Vector<Case> cases = {
            {TypedRef{}, "clicked", "<root/>", EventByNameStatus::no_object},
            {constRef, "clicked", "<root count=\"1\"/>", EventByNameStatus::const_object},
            {Ref(button), longName, "<root/>", EventByNameStatus::unknown_event},
            {Ref(label), "lost", "<root value=\"1\"/>", EventByNameStatus::unknown_event},
            {Ref(strict), "sealed", "<root code=\"1\"/>", EventByNameStatus::not_emittable},
            {Ref(button), "clicked", "<root count=\"many\"/>", EventByNameStatus::bad_fields},
            {Ref(button), "clicked", "<root count=\"1\" ratoi=\"1\"/>", EventByNameStatus::bad_fields},
            {Ref(label), "tagged", Format("<root tag=\"{}\" code=\"1\"/>", fresh), EventByNameStatus::interning},
        };
        for (const Case& refused : cases) {
            XmlDeserializer reader;
            LoadFields(reader, refused.xml);
            const auto outcome = EmitByName(refused.object, refused.event, reader, {}, registry);
            ASSERT_FALSE(outcome.has_value()) << String(refused.xml).c_str();
            EXPECT_EQ(outcome.error().status, refused.status) << outcome.error().message.c_str();
            EXPECT_LT(outcome.error().message.size(), 300U);
        }

        EXPECT_EQ(calls, 0);
        EXPECT_EQ(PoolStrings(), poolBefore);
        EXPECT_FALSE(PoolString::Find(fresh).has_value());
    }

    TEST_F(ObjectEventsByNameTest, ABadFieldIsNamedAndTheReaderKeepsItsErrorsAndItsMode) {
        OebButton button;
        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="many" ratoi="1"/>)");

        const auto refused = EmitByName(Ref(button), "clicked", reader, {}, registry);

        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().message.find("clicked: field 'count'"), String::npos) << refused.error().message.c_str();
        EXPECT_TRUE(reader.HasErrors());
        EXPECT_FALSE(reader.IsStrictValues());
        EXPECT_EQ(reader.GetDiagnostics(), DiagnosticsMode::Off);
    }

    TEST_F(ObjectEventsByNameTest, APoolStringFieldIsReadWhenTheCallerAllowsIt) {
        OebLabel label;
        EventSubscriptions subscriptions;
        PoolString seen;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(label), "tagged", [&](const EventView& view) { seen = Require(view.As<OebTagged>()).tag; }, registry).has_value());
        const String fresh = FreshText("oeb_allowed_text");
        XmlDeserializer refusedReader;
        LoadFields(refusedReader, Format("<root tag=\"{}\"/>", fresh));

        EXPECT_FALSE(EmitByName(Ref(label), "tagged", refusedReader, {}, registry).has_value());
        EXPECT_FALSE(PoolString::Find(fresh).has_value());

        XmlDeserializer allowed;
        LoadFields(allowed, Format("<root tag=\"{}\"/>", fresh));
        ASSERT_TRUE(EmitByName(Ref(label), "tagged", allowed, EmitOptions{.allowInterning = true}, registry).has_value());
        EXPECT_EQ(seen.ToStringView(), StringView(fresh));
    }

    // -------------------------------------------------------------------------
    // Lifetimes: the object, the holder and the node end in either order
    // -------------------------------------------------------------------------

    TEST_F(ObjectEventsByNameTest, TheObjectMayDieBeforeItsHolderAndTheHolderThenHasNothingToReset) {
        auto button = MakeUnique<OebButton>();
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(*button), "clicked", [&](const EventView&) { ++calls; }, registry).has_value());
        button->_clicked.Emit(OebAmount{});

        button.reset();

        EXPECT_EQ(calls, 1);
        EXPECT_EQ(subscriptions.Count(), 1U);
        subscriptions.UnsubscribeAll();
        EXPECT_EQ(subscriptions.Count(), 0U);
    }

    TEST_F(ObjectEventsByNameTest, TheHolderMayDieBeforeTheObjectAndUnsubscribeAllEndsTheSubscriptions) {
        OebButton button;
        int32_t calls = 0;
        {
            EventSubscriptions subscriptions;
            ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "clicked", [&](const EventView&) { ++calls; }, registry).has_value());
            ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "hovered", [&](const EventView&) { ++calls; }, registry).has_value());
            subscriptions.UnsubscribeAll();
            button._clicked.Emit(OebAmount{});
            EXPECT_EQ(calls, 0);
            ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "clicked", [&](const EventView&) { ++calls; }, registry).has_value());
            button._clicked.Emit(OebAmount{});
            EXPECT_EQ(calls, 1);
        }

        button._clicked.Emit(OebAmount{});

        EXPECT_EQ(calls, 1);
        EXPECT_EQ(button._clicked.Channel().ListenerCount(), 0U);
    }

    TEST_F(ObjectEventsByNameTest, AHandlerMayDropItsOwnHolderAndTheFunctionLivesUntilItReturns) {
        OebButton button;
        EventSubscriptions subscriptions;
        int tally = 0;
        bool aliveAfterUnsubscribe = false;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            Ref(button), "clicked",
                            [&subscriptions, &tally, &aliveAfterUnsubscribe, &calls, end = DestroyTally(tally)](const EventView&) {
                                ++calls;
                                subscriptions.UnsubscribeAll();
                                aliveAfterUnsubscribe = tally == 0;
                            },
                            registry)
                        .has_value());

        button._clicked.Emit(OebAmount{});
        button._clicked.Emit(OebAmount{});

        EXPECT_TRUE(aliveAfterUnsubscribe);
        EXPECT_EQ(tally, 1);
        EXPECT_EQ(calls, 1);
    }

    TEST_F(ObjectEventsByNameTest, AHandlerMayDestroyTheHolderThatOwnsIt) {
        OebButton button;
        auto subscriptions = MakeUnique<EventSubscriptions>();
        EventSubscriptions bystander;
        int32_t others = 0;
        int tally = 0;
        bool aliveAfterDestroy = false;
        ASSERT_TRUE(bystander.Subscribe(Ref(button), "clicked", [&](const EventView&) { ++others; }, registry).has_value());
        ASSERT_TRUE(subscriptions
                        ->Subscribe(
                            Ref(button), "clicked",
                            [&subscriptions, &tally, &aliveAfterDestroy, end = DestroyTally(tally)](const EventView&) {
                                subscriptions.reset();
                                aliveAfterDestroy = tally == 0;
                            },
                            registry)
                        .has_value());

        button._clicked.Emit(OebAmount{});
        button._clicked.Emit(OebAmount{});

        EXPECT_TRUE(aliveAfterDestroy);
        EXPECT_EQ(tally, 1);
        EXPECT_EQ(others, 2);
    }

    TEST_F(ObjectEventsByNameTest, AHandlerThatDestroysTheObjectStopsTheDeliveryAndTheHoldersEndSafely) {
        auto button = MakeUnique<OebButton>();
        EventSubscriptions subscriptions;
        int32_t earlier = 0;
        int32_t destroying = 0;
        int tally = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(*button), "clicked", [&](const EventView&) { ++earlier; }, registry).has_value());
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            Ref(*button), "clicked",
                            [&button, &destroying, end = DestroyTally(tally)](const EventView&) {
                                ++destroying;
                                button.reset();
                            },
                            registry)
                        .has_value());

        button->_clicked.Emit(OebAmount{});

        EXPECT_EQ(button, nullptr);
        EXPECT_EQ(destroying, 1);
        EXPECT_EQ(earlier, 0) << "the channel is gone: the listeners it had not reached are not called";
        EXPECT_EQ(subscriptions.Count(), 2U);
        subscriptions.UnsubscribeAll();
        EXPECT_EQ(tally, 1);
    }

    TEST_F(ObjectEventsByNameTest, AnEmitByNameWhoseHandlerDestroysTheObjectTouchesNothingAfterwards) {
        auto button = MakeUnique<OebButton>();
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            Ref(*button), "clicked",
                            [&](const EventView&) {
                                ++calls;
                                button.reset();
                            },
                            registry)
                        .has_value());
        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="1" ratio="1"/>)");

        const auto emitted = EmitByName(Ref(*button), "clicked", reader, {}, registry);

        EXPECT_TRUE(emitted.has_value());
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(button, nullptr);
    }

    TEST_F(ObjectEventsByNameTest, ASubscriptionMadeInsideAHandlerIsCalledFromTheNextEmit) {
        OebButton button;
        EventSubscriptions subscriptions;
        EventSubscriptions later;
        int32_t laterCalls = 0;
        bool subscribed = false;
        ASSERT_TRUE(subscriptions
                        .Subscribe(
                            Ref(button), "clicked",
                            [&](const EventView&) {
                                if (!subscribed) {
                                    subscribed = true;
                                    EXPECT_TRUE(later.Subscribe(Ref(button), "clicked", [&](const EventView&) { ++laterCalls; }, registry).has_value());
                                }
                            },
                            registry)
                        .has_value());

        button._clicked.Emit(OebAmount{});
        EXPECT_EQ(laterCalls, 0);
        button._clicked.Emit(OebAmount{});
        EXPECT_EQ(laterCalls, 1);
    }

    TEST_F(ObjectEventsByNameTest, AByNameSubscriberIsOrderedAmongRawListenersByTheChannelsRule) {
        OebButton button;
        Vector<int32_t> log;
        struct Tagged {
            Vector<int32_t>* log;
            int32_t id;
        };
        Tagged first{&log, 1};
        Tagged third{&log, 3};
        const ObjectEventInvoker push = [](void* instance, const void*) {
            const auto* tagged = static_cast<const Tagged*>(instance);
            tagged->log->push_back(tagged->id);
        };
        ObjectEventLink firstLink;
        ObjectEventLink thirdLink;
        button._clicked.Channel().Connect(firstLink, &first, push);
        EventSubscriptions subscriptions;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "clicked", [&](const EventView&) { log.push_back(2); }, registry).has_value());
        button._clicked.Channel().Connect(thirdLink, &third, push);

        button._clicked.Emit(OebAmount{});

        EXPECT_EQ(log, (Vector<int32_t>{3, 2, 1}));
    }

    // The reader is made outside the counted block and read again by each call: what a reader allocates by its own rule is not the facade's
    TEST_F(ObjectEventsByNameTest, AnEmitByNameAndTheDeliveryToAByNameSubscriberAllocateNothingAfterTheFirst) {
        OebButton button;
        EventSubscriptions subscriptions;
        int32_t calls = 0;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(button), "clicked", [&](const EventView&) { ++calls; }, registry).has_value());
        const TypedRef ref = Ref(button);
        XmlDeserializer reader;
        LoadFields(reader, R"(<root count="3" ratio="1"/>)");
        ASSERT_TRUE(EmitByName(ref, "clicked", reader, {}, registry).has_value());

        ExpectNoAllocations([&] {
            EXPECT_TRUE(EmitByName(ref, "clicked", reader, {}, registry).has_value());
            button._clicked.Emit(OebAmount{.count = 1, .ratio = 1.0f});
        });
        EXPECT_EQ(calls, 3);
    }

    TEST_F(ObjectEventsByNameTest, ClientEmitIsTrueExactlyForAMemberWhoseClientEmitPayloadOptsIn) {
        const TypeInfo& door = Get("OebDoor");

        ASSERT_EQ(door.eventFields.size(), 4U);
        EXPECT_TRUE(registry.FindEvent(door, "opened").event->clientEmit);
        EXPECT_TRUE(registry.FindEvent(door, "pinged").event->clientEmit) << "a fieldless payload opts in as well";
        EXPECT_FALSE(registry.FindEvent(door, "declined").event->clientEmit) << "the flag is there and false";
        EXPECT_FALSE(registry.FindEvent(door, "plain").event->clientEmit) << "no flag";
        EXPECT_FALSE(registry.FindEvent(Get("OebButton"), "clicked").event->clientEmit);
    }

    TEST_F(ObjectEventsByNameTest, AllEventsListsTheAncestorsFirstAndEachNameOnceAtItsNearestDeclaration) {
        const Vector<EventFieldRef> toggle = registry.AllEvents(Get("OebToggle"));
        ASSERT_EQ(toggle.size(), 3U);
        EXPECT_EQ(toggle[0].event->name, "clicked");
        EXPECT_EQ(toggle[1].event->name, "hovered");
        EXPECT_EQ(toggle[2].event->name, "toggled");
        EXPECT_EQ(toggle[0].owner, &Get("OebButton"));
        EXPECT_EQ(toggle[2].owner, &Get("OebToggle"));

        const Vector<EventFieldRef> shifted = registry.AllEvents(Get("OebShifted"));
        ASSERT_EQ(shifted.size(), 3U);
        for (const EventFieldRef& ref : shifted) {
            const EventFieldRef found = registry.FindEvent(Get("OebShifted"), ref.event->name);
            EXPECT_EQ(ref.event, found.event) << String(ref.event->name).c_str();
            EXPECT_EQ(ref.owner, found.owner);
            EXPECT_EQ(ref.offset, found.offset);
        }
        EXPECT_GT(shifted[0].offset, 0U) << "the parent's members carry the offset of its subobject";

        EXPECT_TRUE(registry.AllEvents(Get("OebPlain")).empty());
    }

    TEST_F(ObjectEventsByNameTest, AllEventsListsANameThatAChildDeclaresAgainOnceWithTheChildsPayload) {
        const Vector<EventFieldRef> swing = registry.AllEvents(Get("OebSwing"));

        ASSERT_EQ(swing.size(), 5U) << "four of the door minus the hidden `opened`, plus the two of the child";
        size_t opened = 0;
        for (const EventFieldRef& ref : swing) {
            if (ref.event->name == "opened") {
                ++opened;
                EXPECT_EQ(ref.owner, &Get("OebSwing"));
                EXPECT_EQ(ref.event->payload, OebRecord::GetStaticTypeMeta().typeHash);
            }
        }
        EXPECT_EQ(opened, 1U);
        EXPECT_EQ(swing[0].event->name, "pinged") << "the door's members first, in their order";
        EXPECT_EQ(swing[3].event->name, "opened") << "the child's own after them";
        EXPECT_EQ(registry.FindEvent(Get("OebSwing"), "opened").event, swing[3].event);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectOfAnEmptyPathIsTheRootItself) {
        OebPanel panel;
        const TypedRef root = Ref(panel);

        const auto resolved = ResolveObject(root, "", registry);

        ASSERT_TRUE(resolved.has_value());
        EXPECT_EQ(resolved->object.object, root.object);
        EXPECT_EQ(resolved->object.type, root.type);
        EXPECT_FALSE(resolved->readOnly);
        EXPECT_FALSE(resolved->hidden);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectFindsAnObjectHeldByValueAtTheMembersOwnAddress) {
        OebPanel panel;

        const auto one = ResolveObject(Ref(panel), "first", registry);
        const auto two = ResolveObject(Ref(panel), "frame.second", registry);

        ASSERT_TRUE(one.has_value());
        EXPECT_EQ(one->object.object, &panel.first);
        EXPECT_EQ(one->object.type, &Get("OebButton"));
        ASSERT_TRUE(two.has_value());
        EXPECT_EQ(two->object.object, &panel.frame.second);
        EXPECT_EQ(two->object.type, &Get("OebToggle"));
        EXPECT_FALSE(two->object.isConst);
    }

    TEST_F(ObjectEventsByNameTest, TheAddressResolveObjectGivesIsTheOneAnEmitReaches) {
        OebPanel panel;
        const auto resolved = ResolveObject(Ref(panel), "frame.first", registry);
        ASSERT_TRUE(resolved.has_value());
        Seen seen;
        ObjectEventLink link;
        panel.frame.first._clicked.Channel().Connect(link, &seen, &RecordAmount);

        XmlDeserializer fields;
        LoadFields(fields, "<fields count=\"6\"/>");
        ASSERT_TRUE(EmitByName(resolved->object, "clicked", fields, {}, registry).has_value());

        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(seen.lastCount, 6);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectFindsAnObjectFieldOfTheParentThroughTheDerivedRoot) {
        OebFancyPanel panel;

        const auto parents = ResolveObject(Ref(panel), "first", registry);
        const auto own = ResolveObject(Ref(panel), "extra", registry);

        ASSERT_TRUE(parents.has_value());
        EXPECT_EQ(parents->object.object, &panel.first);
        ASSERT_TRUE(own.has_value());
        EXPECT_EQ(own->object.object, &panel.extra);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectReportsAReadonlyAndAHiddenFieldOnTheWayAndTheLastOne) {
        OebPanel panel;

        const auto locked = ResolveObject(Ref(panel), "locked", registry);
        const auto secret = ResolveObject(Ref(panel), "secret", registry);

        ASSERT_TRUE(locked.has_value());
        EXPECT_TRUE(locked->readOnly);
        EXPECT_FALSE(locked->hidden);
        EXPECT_EQ(locked->object.object, &panel.locked);
        ASSERT_TRUE(secret.has_value());
        EXPECT_TRUE(secret->hidden);
        EXPECT_FALSE(secret->readOnly);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectKeepsTheConstnessOfTheRoot) {
        OebPanel panel;
        const OebPanel& view = panel;

        const auto resolved = ResolveObject(Ref(view), "first", registry);

        ASSERT_TRUE(resolved.has_value());
        EXPECT_TRUE(resolved->object.isConst);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectRefusesWhatIsNotAnObjectHeldByValue) {
        OebPanel panel;
        const TypedRef root = Ref(panel);
        const auto code = [&](StringView path) {
            const auto resolved = ResolveObject(root, path, registry);
            EXPECT_FALSE(resolved.has_value()) << String(path).c_str();
            return resolved.has_value() ? PropertyErrorCode::invalid_path : resolved.error().code;
        };

        EXPECT_EQ(code("number"), PropertyErrorCode::type_mismatch) << "a number is no object";
        EXPECT_EQ(code("text"), PropertyErrorCode::type_mismatch);
        EXPECT_EQ(code("buttons"), PropertyErrorCode::not_found) << "a list is not followed";
        EXPECT_EQ(code("buttons[0]"), PropertyErrorCode::not_found);
        EXPECT_EQ(code("buttons[0].size"), PropertyErrorCode::not_found);
        EXPECT_EQ(code("number.x"), PropertyErrorCode::not_found);
        EXPECT_EQ(code("nothing"), PropertyErrorCode::not_found);
        EXPECT_EQ(code("first.nothing"), PropertyErrorCode::not_found);
        EXPECT_EQ(code("lost"), PropertyErrorCode::not_found) << "an object whose type is not registered";
        EXPECT_EQ(code("first..x"), PropertyErrorCode::invalid_path);
        EXPECT_EQ(code("1first"), PropertyErrorCode::invalid_path);
        EXPECT_EQ(code(String(PropertyPathLimits::kMaxPathBytes + 1, 'a')), PropertyErrorCode::too_long);
    }

    TEST_F(ObjectEventsByNameTest, ResolveObjectOfAnEmptyRootIsNotFoundAndInternsNothing) {
        OebPanel panel;
        const size_t before = PoolStrings();

        EXPECT_EQ(ResolveObject(TypedRef{}, "", registry).error().code, PropertyErrorCode::not_found);
        EXPECT_EQ(ResolveObject(TypedRef{}, "first", registry).error().code, PropertyErrorCode::not_found);
        const String fresh = FreshText("no_such_field");
        EXPECT_FALSE(ResolveObject(Ref(panel), fresh, registry).has_value());

        EXPECT_EQ(PoolStrings(), before);
    }

    TEST_F(ObjectEventsByNameTest, LiveCountDropsASubscriptionWhoseObjectDiedAndCountDoesNot) {
        auto button = MakeUnique<OebButton>();
        OebButton other;
        EventSubscriptions subscriptions;
        ASSERT_TRUE(subscriptions.Subscribe(Ref(*button), "clicked", [](const EventView&) {}, registry).has_value());
        ASSERT_TRUE(subscriptions.Subscribe(Ref(other), "clicked", [](const EventView&) {}, registry).has_value());
        EXPECT_EQ(subscriptions.Count(), 2U);
        EXPECT_EQ(subscriptions.LiveCount(), 2U);

        button.reset();

        EXPECT_EQ(subscriptions.Count(), 2U);
        EXPECT_EQ(subscriptions.LiveCount(), 1U);
        subscriptions.UnsubscribeAll();
        EXPECT_EQ(subscriptions.LiveCount(), 0U);
    }

}  // namespace BECore::Tests
