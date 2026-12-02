// The hook of the type registry that reaches the channel of an event by its type (`TypeInfo::events`, Reflection/EventOps.h).

#include "EventsByNameTest.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <Common/Require.h>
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

        /// Strict values and unknown keys as errors: how the by-name calls read (`StrictArguments`, Reflection/MethodCall.h)
        void MakeStrict(IDeserializer& reader) {
            reader.SetStrictValues(true);
            reader.SetDiagnostics(DiagnosticsMode::Error);
        }

        class EventsByNameTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnMoved>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnPing>()));
                ASSERT_TRUE(registry.Register(MakeTypeInfo<EbnSealed>()));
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
        MakeStrict(unknownKey);
        LoadFields(unknownKey, R"(<root count="1" ratoi="2"/>)");
        EXPECT_FALSE(ops.emitFrom(unknownKey));
        EXPECT_TRUE(unknownKey.HasErrors());

        XmlDeserializer wrongType;
        MakeStrict(wrongType);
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

}  // namespace BECore::Tests
