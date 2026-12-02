// What the type registry knows of the event members of a class (`TypeInfo::eventFields`, `TypeRegistry::FindEvent`, Reflection/ObjectEvent.h).

#include "ObjectEventsByNameTest.h"

#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <Common/Require.h>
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

}  // namespace BECore::Tests
