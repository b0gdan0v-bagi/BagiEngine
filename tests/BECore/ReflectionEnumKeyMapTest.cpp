#include "ReflectionEnumKeyMapTest.h"

#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/Printers.h>
#include <Generated/ReflectionEnumKeyMapTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace EnumKeyMapData;

    namespace {

        EnumKeyMaps MakeMaps() {
            EnumKeyMaps maps;
            maps.hashed = {{EnumKeyElement::Storm, 3}, {EnumKeyElement::Fire, 1}};
            maps.fixed.emplace(EnumKeyElement::Frost, 2);
            maps.ordered = {{EnumKeyElement::Frost, "cold"}, {EnumKeyElement::Fire, "hot"}};
            return maps;
        }

        template <typename Serializer>
        void SaveMaps(Serializer& serializer, const EnumKeyMaps& maps) {
            ASSERT_TRUE(serializer.BeginObject("State"));
            maps.Serialize(serializer);
            serializer.EndObject();
        }

        void LoadMaps(IDeserializer& deserializer, EnumKeyMaps& maps) {
            ASSERT_TRUE(deserializer.BeginObject("State"));
            maps.Deserialize(deserializer);
            deserializer.EndObject();
        }

        void ExpectSame(const EnumKeyMaps& actual, const EnumKeyMaps& expected) {
            EXPECT_EQ(actual.hashed, expected.hashed);
            EXPECT_EQ(actual.fixed.size(), expected.fixed.size());
            EXPECT_EQ(actual.fixed.count(EnumKeyElement::Frost), 1u);
            EXPECT_EQ(actual.ordered, expected.ordered);
        }

    }  // namespace

    TEST(ReflectionEnumKeyMapTest, XmlWritesTheKeysByNameAndReadsThemBack) {
        const EnumKeyMaps source = MakeMaps();
        XmlSerializer serializer;
        SaveMaps(serializer, source);
        const String xml = serializer.SaveToString();
        EXPECT_NE(xml.find("key=\"Storm\""), String::npos) << xml.c_str();
        EXPECT_NE(xml.find("key=\"Frost\""), String::npos) << xml.c_str();

        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(xml));
        EnumKeyMaps loaded;
        LoadMaps(deserializer, loaded);
        EXPECT_FALSE(deserializer.HasErrors());
        ExpectSame(loaded, source);
    }

    TEST(ReflectionEnumKeyMapTest, BinaryRoundTrips) {
        const EnumKeyMaps source = MakeMaps();
        BinarySerializer serializer;
        SaveMaps(serializer, source);

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));
        EnumKeyMaps loaded;
        LoadMaps(deserializer, loaded);
        EXPECT_FALSE(deserializer.HasErrors());
        ExpectSame(loaded, source);
    }

    TEST(ReflectionEnumKeyMapTest, AnEntryUnderAnUnknownNameIsLeftOutWithAFinding) {
        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(DiagnosticsMode::Warn);
        ASSERT_TRUE(deserializer.LoadFromString("<State>"
                                                "<hashed><entry key=\"Void\" value=\"9\"/><entry key=\"Fire\" value=\"1\"/></hashed>"
                                                "<fixed/>"
                                                "<ordered><entry key=\"Frost\" value=\"cold\"/><entry key=\"Void\" value=\"none\"/></ordered>"
                                                "</State>"));
        EnumKeyMaps loaded;
        loaded.Deserialize(deserializer);
        deserializer.FinishLoad();

        EXPECT_FALSE(deserializer.HasErrors());
        EXPECT_EQ(loaded.hashed, (HashMap<EnumKeyElement, int32_t>{{EnumKeyElement::Fire, 1}}));
        EXPECT_EQ(loaded.ordered, (Map<EnumKeyElement, String>{{EnumKeyElement::Frost, "cold"}}));
        ASSERT_EQ(deserializer.GetWarnings().size(), 2u);
        for (const DeserializeError& warning : deserializer.GetWarnings()) {
            EXPECT_NE(warning.errorMessage.find("'Void'"), String::npos) << warning.errorMessage.c_str();
        }
    }

}  // namespace BECore::Tests
