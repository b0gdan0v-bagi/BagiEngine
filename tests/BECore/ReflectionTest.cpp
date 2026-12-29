#include "ReflectionTest.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/RefCounted/New.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <EASTL/map.h>
#include <Generated/ReflectionTest.gen.hpp>

// =========================================================================
// Compile-time checks (requires the generated ReflectionTraits): a regression breaks the build
// =========================================================================

namespace BECore::Tests {

    static_assert(HasReflection<TestData::Player>, "Player should have reflection");
    static_assert(HasReflection<TestData::Inventory>, "Inventory should have reflection");
    static_assert(HasReflection<TestData::SavedGameState>, "SavedGameState should have reflection");

    static_assert(FieldCount<TestData::Player>() == 4, "Player should have 4 fields");
    static_assert(FieldCount<TestData::Inventory>() == 2, "Inventory should have 2 fields");
    static_assert(FieldCount<TestData::SavedGameState>() == 3, "SavedGameState should have 3 fields");

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    static_assert(HasField<TestData::Player>("health"), "Player should have 'health' field");
    static_assert(HasField<TestData::Player>("speed"), "Player should have 'speed' field");
    static_assert(HasField<TestData::Player>("name"), "Player should have 'name' field");
    static_assert(HasField<TestData::Player>("isAlive"), "Player should have 'isAlive' field");
    static_assert(!HasField<TestData::Player>("mana"), "Player should not have 'mana' field");

    static_assert(GetFieldInfo<TestData::Player, 0>().name == "health");
    static_assert(GetFieldInfo<TestData::Player, 1>().name == "speed");
    static_assert(GetFieldInfo<TestData::Player, 2>().name == "name");
    static_assert(GetFieldInfo<TestData::Player, 3>().name == "isAlive");

    static_assert(HasMethodReflection<TestData::Player>, "Player should have method reflection");
    static_assert(MethodCount<TestData::Player>() == 4, "Player should have 4 reflected methods");

    static_assert(HasMethod<TestData::Player>("TakeDamage"), "Player should have 'TakeDamage' method");
    static_assert(HasMethod<TestData::Player>("Heal"), "Player should have 'Heal' method");
    static_assert(HasMethod<TestData::Player>("IsDead"), "Player should have 'IsDead' method");
    static_assert(HasMethod<TestData::Player>("GetHealthPercent"), "Player should have 'GetHealthPercent' method");
    static_assert(!HasMethod<TestData::Player>("Fly"), "Player should not have 'Fly' method");

    static_assert(GetMethodInfo<TestData::Player, 0>().name == "TakeDamage");
    static_assert(GetMethodInfo<TestData::Player, 1>().name == "Heal");
#pragma GCC diagnostic pop

    // Binary serializers implement the same split interfaces as XML
    static_assert(std::is_base_of_v<ISerializer, BinarySerializer>);
    static_assert(std::is_base_of_v<IDeserializer, BinaryDeserializer>);
    static_assert(BinaryFormat::HeaderSize == 10, "Header: magic(4) + version(2) + payload size(4)");

}  // namespace BECore::Tests

namespace BECore {

    int32_t TestData::Player::TakeDamage(int32_t amount) {
        health -= amount;
        if (health <= 0) {
            health = 0;
            isAlive = false;
        }
        return health;
    }

    void TestData::Player::Heal(int32_t amount) {
        health += amount;
        if (health > 0) {
            isAlive = true;
        }
    }

    bool TestData::Player::IsDead() const {
        return health <= 0;
    }

    float TestData::Player::GetHealthPercent() const {
        return static_cast<float>(health) * kPercent / static_cast<float>(kFullHealth);
    }

}  // namespace BECore

namespace BECore::Tests {

    namespace {

        /// Saves @p value as <objectName> with one @p key entry and returns the XML text.
        template <typename T>
        String SaveToXml(StringView objectName, StringView key, const T& value) {
            XmlSerializer serializer;
            if (serializer.BeginObject(objectName)) {
                Ser::Save(serializer, value, key);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        /// Loads the @p key entry of <objectName> from @p xml into @p out. Use through ASSERT_NO_FATAL_FAILURE.
        template <typename T>
        void LoadFromXml(const String& xml, StringView objectName, StringView key, T& out) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml)) << "Failed to load XML:\n" << xml.c_str();
            if (deserializer.BeginObject(objectName)) {
                Ser::Load(deserializer, out, key);
                deserializer.EndObject();
            }
        }

        /// Serializes a Player into <Player ...>.
        String SavePlayer(const TestData::Player& player) {
            XmlSerializer serializer;
            if (serializer.BeginObject("Player")) {
                player.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        /// Loads a Player from @p xml into @p out. Use through ASSERT_NO_FATAL_FAILURE.
        void LoadPlayer(const String& xml, TestData::Player& out) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml)) << "Failed to load XML:\n" << xml.c_str();
            if (deserializer.BeginObject("Player")) {
                out.Deserialize(deserializer);
                deserializer.EndObject();
            }
        }

        void ExpectPlayersEqual(const TestData::Player& actual, const TestData::Player& expected) {
            EXPECT_EQ(actual.health, expected.health);
            EXPECT_EQ(actual.speed, expected.speed);
            EXPECT_EQ(actual.name, expected.name);
            EXPECT_EQ(actual.isAlive, expected.isAlive);
        }

        using ByteBuffer = Vector<uint8_t>;

        /// Joins the deserializer errors into one line for assertion messages.
        String DescribeErrors(const IDeserializer& deserializer) {
            String text;
            for (const auto& error : deserializer.GetErrors()) {
                text.append(Format("[{}: {}] ", error.path.c_str(), error.errorMessage.c_str()));
            }
            return text;
        }

        /// Saves @p value as <objectName> with one @p key entry and returns the binary stream.
        template <typename T>
        ByteBuffer SaveToBinary(StringView objectName, StringView key, const T& value) {
            BinarySerializer serializer;
            if (serializer.BeginObject(objectName)) {
                Ser::Save(serializer, value, key);
                serializer.EndObject();
            }
            return serializer.GetData();
        }

        /// Loads the @p key entry of <objectName> from @p data into @p out. Use through ASSERT_NO_FATAL_FAILURE.
        template <typename T>
        void LoadFromBinary(const ByteBuffer& data, StringView objectName, StringView key, T& out) {
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(data)) << DescribeErrors(deserializer).c_str();
            ASSERT_TRUE(deserializer.BeginObject(objectName)) << "the object is missing from the binary stream";
            Ser::Load(deserializer, out, key);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors()) << DescribeErrors(deserializer).c_str();
        }

        /// Binary round-trip of one value; @p loaded is pre-set by the caller to prove that loading overwrites it.
        template <typename T>
        void ExpectBinaryRoundTrip(const T& original, T loaded) {
            const ByteBuffer data = SaveToBinary("RoundTrip", "value", original);
            ASSERT_NO_FATAL_FAILURE(LoadFromBinary(data, "RoundTrip", "value", loaded));
            EXPECT_TRUE(loaded == original) << "the value changed during the binary round-trip";
        }

        ByteBuffer SavePlayerBinary(const TestData::Player& player) {
            BinarySerializer serializer;
            if (serializer.BeginObject("Player")) {
                player.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.GetData();
        }

        /// Loads a Player from @p data into @p out. Use through ASSERT_NO_FATAL_FAILURE.
        void LoadPlayerBinary(const ByteBuffer& data, TestData::Player& out) {
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(data)) << DescribeErrors(deserializer).c_str();
            ASSERT_TRUE(deserializer.BeginObject("Player")) << "Player is missing from the binary stream";
            out.Deserialize(deserializer);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors()) << DescribeErrors(deserializer).c_str();
        }

        /// Name indices of the table that MakeStream() puts in front of the entries of a version 2 stream
        constexpr uint8_t kNameA = 0;
        constexpr uint8_t kNameO = 1;
        constexpr uint8_t kNameS = 2;
        constexpr uint8_t kNameX = 3;

        /**
         * Header of @p version + @p payload, with a consistent payload size, for hand-made (valid or corrupt) streams.
         * Version 2 puts the table {"a", "o", "s", "x"} (kNameA...) before the payload, so an entry names itself by index.
         */
        ByteBuffer MakeStream(uint16_t version, std::initializer_list<uint8_t> payload) {
            // clang-format off
            static constexpr uint8_t kTable[] = {
                0x04, 0x00, 0x00, 0x00,                                                         // count
                0x04, 0x00, 0x00, 0x00,                                                         // charBytes
                0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,  // end[]
                'a', 'o', 's', 'x',
            };
            // clang-format on
            ByteBuffer body;
            if (version == BinaryFormat::TabledVersion) {
                body.insert(body.end(), kTable, kTable + sizeof(kTable));
            }
            body.insert(body.end(), payload.begin(), payload.end());

            ByteBuffer stream;
            stream.insert(stream.end(), BinaryFormat::Magic, BinaryFormat::Magic + sizeof(BinaryFormat::Magic));
            stream.insert(stream.end(), reinterpret_cast<const uint8_t*>(&version), reinterpret_cast<const uint8_t*>(&version) + sizeof(version));
            const auto payloadSize = static_cast<uint32_t>(body.size());
            stream.insert(stream.end(), reinterpret_cast<const uint8_t*>(&payloadSize), reinterpret_cast<const uint8_t*>(&payloadSize) + sizeof(payloadSize));
            stream.insert(stream.end(), body.begin(), body.end());
            return stream;
        }

        void PatchU32(ByteBuffer& data, size_t offset, uint32_t value) {
            std::memcpy(data.data() + offset, &value, sizeof(value));
        }

        /// A stream that uses nested objects, arrays of objects, maps, strings and numbers.
        ByteBuffer MakeRichDocument() {
            TestData::SavedGameState state;
            state.player.health = 64;
            state.player.speed = 2.5f;
            state.player.name = "Rich"_intern;
            state.inventory.gold = 900;
            state.inventory.itemCount = 3;
            state.level = 4;

            Vector<TestData::Player> players(3);
            players[0].name = "First"_intern;
            players[1].health = 7;
            players[2].isAlive = false;

            const Map<String, int32_t> scores = {{"alpha", 1}, {"bravo", 2}, {"charlie", 3}};

            BinarySerializer serializer;
            if (serializer.BeginObject("Doc")) {
                Ser::Save(serializer, state, "state");
                Ser::Save(serializer, players, "players");
                Ser::Save(serializer, scores, "scores");
                serializer.WriteAttribute("title", StringView("a title"));
                serializer.EndObject();
            }
            return serializer.GetData();
        }

        /// Reads everything MakeRichDocument wrote. Used on mutated streams: the result does not matter, it must not crash.
        void ReadRichDocument(BinaryDeserializer& deserializer) {
            if (!deserializer.BeginObject("Doc")) {
                return;
            }
            TestData::SavedGameState state;
            Ser::Load(deserializer, state, "state");
            Vector<TestData::Player> players;
            Ser::Load(deserializer, players, "players");
            Map<String, int32_t> scores;
            Ser::Load(deserializer, scores, "scores");
            String title;
            deserializer.ReadAttribute("title", title);
            deserializer.EndObject();
        }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        /// Write() and WriteAttribute() must produce entries that Read() and ReadAttribute() both find.
        template <typename T>
        void ExpectScalarRoundTrip(T value) {
            BinarySerializer serializer;
            serializer.Write("viaWrite", value);
            serializer.WriteAttribute("viaAttribute", value);

            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData())) << DescribeErrors(deserializer).c_str();

            for (const char* key : {"viaWrite", "viaAttribute"}) {
                SCOPED_TRACE(key);

                T viaRead{};
                ASSERT_TRUE(deserializer.Read(key, viaRead));
                // Compared as bytes so that NaN and -0.0 count as exact matches
                EXPECT_EQ(std::memcmp(&viaRead, &value, sizeof(T)), 0) << "Read()";

                T viaReadAttribute{};
                ASSERT_TRUE(deserializer.ReadAttribute(key, viaReadAttribute));
                EXPECT_EQ(std::memcmp(&viaReadAttribute, &value, sizeof(T)), 0) << "ReadAttribute()";
            }
            EXPECT_FALSE(deserializer.HasErrors()) << DescribeErrors(deserializer).c_str();
        }

        /// The object "texts" written with literals and char pointers, through whatever static type @p serializer has
        template <typename Serializer>
        void WriteCharPointers(Serializer& serializer) {
            const char* const pointer = "from a pointer";
            const char* const none = nullptr;
            if (serializer.BeginObject("texts")) {
                serializer.Write("element", "literal");
                serializer.WriteAttribute("attribute", "literal");
                serializer.Write("elementPointer", pointer);
                serializer.WriteAttribute("attributePointer", pointer);
                serializer.Write("noElement", none);
                serializer.WriteAttribute("noAttribute", none);
                serializer.EndObject();
            }
        }

        /// What WriteCharPointers wrote. Use through ASSERT_NO_FATAL_FAILURE.
        void ExpectCharPointerTexts(IDeserializer& reader) {
            ASSERT_TRUE(reader.BeginObject("texts"));
            const auto expectElement = [&reader](StringView name, StringView expected) {
                String text = "stale";
                EXPECT_TRUE(reader.Read(name, text));
                EXPECT_EQ(StringView(text), expected);
            };
            const auto expectAttribute = [&reader](StringView name, StringView expected) {
                String text = "stale";
                EXPECT_TRUE(reader.ReadAttribute(name, text));
                EXPECT_EQ(StringView(text), expected);
            };
            expectElement("element", "literal");
            expectAttribute("attribute", "literal");
            expectElement("elementPointer", "from a pointer");
            expectAttribute("attributePointer", "from a pointer");
            expectElement("noElement", "");
            expectAttribute("noAttribute", "");
            reader.EndObject();
            EXPECT_FALSE(reader.HasErrors());
        }
#pragma GCC diagnostic pop

    }  // namespace

    TEST(ReflectionTest, CompileTimeChecks) {
        SUCCEED() << "The static_asserts at the top of this file are the check";
    }

    TEST(ReflectionTest, FieldAccess) {
        TestData::Player player;
        player.health = 42;
        player.speed = 3.14f;
        player.name = "TestPlayer"_intern;
        player.isAlive = false;

        int fieldCount = 0;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        ForEachField(player, [&](StringView, auto&) { fieldCount++; });
#pragma GCC diagnostic pop

        EXPECT_EQ(fieldCount, 4) << "ForEachField should visit every reflected field";
    }

    TEST(ReflectionTest, XmlSerialization) {
        TestData::Player original;
        original.health = 75;
        original.speed = 10.5f;
        original.name = "Hero"_intern;
        original.isAlive = true;

        const String xml = SavePlayer(original);

        TestData::Player loaded;
        loaded.health = 0;
        loaded.speed = 0.0f;
        loaded.isAlive = false;
        ASSERT_NO_FATAL_FAILURE(LoadPlayer(xml, loaded));

        ExpectPlayersEqual(loaded, original);
    }

    TEST(ReflectionTest, BinarySerialization) {
        TestData::Player original;
        original.health = 75;
        original.speed = 10.5f;
        original.name = "Hero"_intern;
        original.isAlive = true;

        const ByteBuffer data = SavePlayerBinary(original);

        TestData::Player loaded;
        loaded.health = 0;
        loaded.speed = 0.0f;
        loaded.isAlive = false;
        ASSERT_NO_FATAL_FAILURE(LoadPlayerBinary(data, loaded));

        ExpectPlayersEqual(loaded, original);
    }

    TEST(ReflectionTest, BinaryNestedObjects) {
        TestData::SavedGameState original;
        original.player.health = 12;
        original.player.speed = 7.25f;
        original.player.name = "Nested"_intern;
        original.player.isAlive = false;
        original.inventory.gold = 1500;
        original.inventory.itemCount = 7;
        original.level = 9;

        const ByteBuffer data = SaveToBinary("Save", "state", original);

        TestData::SavedGameState loaded;
        loaded.player.health = 0;
        loaded.player.speed = 0.0f;
        loaded.player.isAlive = true;
        loaded.inventory.gold = 0;
        loaded.inventory.itemCount = 0;
        loaded.level = 0;
        ASSERT_NO_FATAL_FAILURE(LoadFromBinary(data, "Save", "state", loaded));

        ExpectPlayersEqual(loaded.player, original.player);
        EXPECT_EQ(loaded.inventory.gold, original.inventory.gold);
        EXPECT_EQ(loaded.inventory.itemCount, original.inventory.itemCount);
        EXPECT_EQ(loaded.level, original.level);
    }

    TEST(ReflectionTest, AValueEqualToTheTypesDefaultOverwritesTheFieldsOwnDefault) {
        TestData::Player original;
        original.health = 0;
        original.speed = 0.0f;
        original.isAlive = false;

        {
            SCOPED_TRACE("XML");
            TestData::Player loaded;
            ASSERT_NO_FATAL_FAILURE(LoadPlayer(SavePlayer(original), loaded));
            ExpectPlayersEqual(loaded, original);
        }
        {
            SCOPED_TRACE("binary");
            TestData::Player loaded;
            ASSERT_NO_FATAL_FAILURE(LoadPlayerBinary(SavePlayerBinary(original), loaded));
            ExpectPlayersEqual(loaded, original);
        }
    }

    TEST(ReflectionTest, ACharPointerIsWrittenAsTextByEverySerializer) {
        for (const bool throughBase : {false, true}) {
            SCOPED_TRACE(throughBase ? "through ISerializer" : "through the serializer's own type");
            const auto write = [throughBase](auto& serializer) {
                if (throughBase) {
                    WriteCharPointers(static_cast<ISerializer&>(serializer));
                } else {
                    WriteCharPointers(serializer);
                }
            };
            {
                SCOPED_TRACE("XML");
                XmlSerializer serializer;
                write(serializer);
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(serializer.SaveToString()));
                ASSERT_NO_FATAL_FAILURE(ExpectCharPointerTexts(reader));
            }
            {
                SCOPED_TRACE("binary");
                BinarySerializer serializer;
                write(serializer);
                BinaryDeserializer reader;
                ASSERT_TRUE(reader.LoadFromBuffer(serializer.GetData()));
                ASSERT_NO_FATAL_FAILURE(ExpectCharPointerTexts(reader));
            }
            {
                SCOPED_TRACE("JSON");
                String text;
                JsonWriter writer(text);
                JsonStreamSerializer serializer(writer);
                write(serializer);
                serializer.Finish();
                JsonDeserializer reader;
                ASSERT_TRUE(reader.Load(text)) << text.c_str();
                ASSERT_NO_FATAL_FAILURE(ExpectCharPointerTexts(reader));
            }
        }
    }

    TEST(ReflectionTest, BinaryIsSmallerThanXml) {
        TestData::SavedGameState state;
        state.player.health = 80;
        state.player.speed = 4.5f;
        state.player.name = "Compact"_intern;
        state.inventory.gold = 300;
        state.inventory.itemCount = 5;
        state.level = 3;

        // Every name is stored once in the string table, so the size advantage is for a document whose shape repeats
        Vector<TestData::SavedGameState> states(8, state);
        const ByteBuffer binary = SaveToBinary("Save", "state", states);
        const String xml = SaveToXml("Save", "state", states);

        EXPECT_LT(binary.size(), xml.size()) << "binary " << binary.size() << " bytes, XML " << xml.size() << " bytes";
    }

    TEST(ReflectionTest, BinaryContainers) {
        {
            SCOPED_TRACE("eastl::map");
            const Map<String, int32_t> original = {{"charlie", 3}, {"alpha", 1}, {"bravo", 2}};
            ExpectBinaryRoundTrip(original, Map<String, int32_t>{{"stale", 99}});
        }
        {
            SCOPED_TRACE("eastl::hash_map");
            const HashMap<String, int32_t> original = {{"zebra", 26}, {"apple", 1}, {"mango", 13}};
            ExpectBinaryRoundTrip(original, HashMap<String, int32_t>{{"stale", 99}});
        }
        {
            SCOPED_TRACE("eastl::fixed_vector");
            SmallVector<int32_t, 8> original;
            original.push_back(10);
            original.push_back(20);
            original.push_back(30);
            ExpectBinaryRoundTrip(original, SmallVector<int32_t, 8>{99});
        }
        {
            SCOPED_TRACE("eastl::vector of strings");
            const Vector<String> original = {"one", "", "three"};
            ExpectBinaryRoundTrip(original, Vector<String>{"stale"});
        }
        {
            SCOPED_TRACE("eastl::array");
            const Array<float, 3> original = {1.0f, 2.5f, 3.75f};
            ExpectBinaryRoundTrip(original, Array<float, 3>{});
        }
        {
            SCOPED_TRACE("eastl::pair");
            const Pair<int32_t, String> original = {42, String("hello")};
            ExpectBinaryRoundTrip(original, Pair<int32_t, String>{0, String{}});
        }
        {
            SCOPED_TRACE("Optional with value");
            ExpectBinaryRoundTrip(Optional<int32_t>(77), Optional<int32_t>{});
        }
        {
            SCOPED_TRACE("Optional without value: the key is absent and loading resets the target");
            ExpectBinaryRoundTrip(Optional<int32_t>{}, Optional<int32_t>(55));
        }
        {
            SCOPED_TRACE("empty eastl::vector");
            ExpectBinaryRoundTrip(Vector<int32_t>{}, Vector<int32_t>{1, 2, 3});
        }
    }

    TEST(ReflectionTest, BinaryArrayShorterThanTarget) {
        const Array<int32_t, 2> small = {7, 8};
        const ByteBuffer data = SaveToBinary("PartialArr", "values", small);

        Array<int32_t, 4> loaded = {99, 99, 99, 99};
        ASSERT_NO_FATAL_FAILURE(LoadFromBinary(data, "PartialArr", "values", loaded));

        EXPECT_EQ(loaded[0], 7);
        EXPECT_EQ(loaded[1], 8);
        EXPECT_EQ(loaded[2], 0) << "elements missing from the stream are value-initialized";
        EXPECT_EQ(loaded[3], 0) << "elements missing from the stream are value-initialized";
    }

    TEST(ReflectionTest, BinaryReflectedObjectsInContainers) {
        // Array of reflected objects
        {
            SCOPED_TRACE("eastl::vector<Player>");
            Vector<TestData::Player> original(3);
            original[0].name = "First"_intern;
            original[1].health = 7;
            original[1].speed = 1.5f;
            original[2].isAlive = false;

            const ByteBuffer data = SaveToBinary("Party", "players", original);

            Vector<TestData::Player> loaded(1);
            ASSERT_NO_FATAL_FAILURE(LoadFromBinary(data, "Party", "players", loaded));

            ASSERT_EQ(loaded.size(), original.size());
            for (size_t i = 0; i < original.size(); ++i) {
                SCOPED_TRACE(i);
                ExpectPlayersEqual(loaded[i], original[i]);
            }
        }

        // Map whose values are reflected objects: "key" and the object's own fields share one element
        {
            SCOPED_TRACE("eastl::map<string, Player>");
            Map<String, TestData::Player> original;
            original["bob"].health = 10;
            original["bob"].name = "Bob"_intern;
            original["alice"].health = 20;
            original["alice"].isAlive = false;

            const ByteBuffer data = SaveToBinary("Roster", "players", original);

            Map<String, TestData::Player> loaded;
            ASSERT_NO_FATAL_FAILURE(LoadFromBinary(data, "Roster", "players", loaded));

            ASSERT_EQ(loaded.size(), original.size());
            for (const auto& [name, player] : original) {
                const auto it = loaded.find(name);
                ASSERT_TRUE(it != loaded.end()) << "entry '" << name.c_str() << "' is missing";
                ExpectPlayersEqual(it->second, player);
            }
        }
    }

    TEST(ReflectionTest, BinaryLargeArray) {
        Vector<int32_t> original;
        original.reserve(20000);
        for (int32_t i = 0; i < 20000; ++i) {
            original.push_back(i * 3 - 1000);
        }
        ExpectBinaryRoundTrip(original, Vector<int32_t>{});
    }

    TEST(ReflectionTest, BinaryScalarTypes) {
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<bool>(true));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<bool>(false));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int8_t>(std::numeric_limits<int8_t>::min()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int8_t>(std::numeric_limits<int8_t>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<uint8_t>(std::numeric_limits<uint8_t>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int16_t>(std::numeric_limits<int16_t>::min()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<uint16_t>(std::numeric_limits<uint16_t>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int32_t>(std::numeric_limits<int32_t>::min()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int32_t>(std::numeric_limits<int32_t>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<uint32_t>(std::numeric_limits<uint32_t>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int64_t>(std::numeric_limits<int64_t>::min()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<int64_t>(std::numeric_limits<int64_t>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<uint64_t>(std::numeric_limits<uint64_t>::max()));
    }

    TEST(ReflectionTest, BinaryFloatingPointIsBitExact) {
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<float>(3.14159274f));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<float>(-0.0f));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<float>(std::numeric_limits<float>::max()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<float>(std::numeric_limits<float>::denorm_min()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<float>(std::numeric_limits<float>::infinity()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<float>(std::numeric_limits<float>::quiet_NaN()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<double>(2.718281828459045));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<double>(-0.0));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<double>(std::numeric_limits<double>::lowest()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<double>(-std::numeric_limits<double>::infinity()));
        ASSERT_NO_FATAL_FAILURE(ExpectScalarRoundTrip<double>(std::numeric_limits<double>::quiet_NaN()));
    }

    TEST(ReflectionTest, BinaryStrings) {
        const String longText(100000, 'x');
        const char embeddedNul[] = {'a', '\0', 'b'};

        BinarySerializer serializer;
        serializer.WriteAttribute("empty", StringView(""));
        serializer.WriteAttribute("utf8", StringView("h\xC3\xA9llo w\xC3\xB6rld \xE2\x9C\x93"));
        serializer.WriteAttribute("embeddedNul", StringView(embeddedNul, sizeof(embeddedNul)));
        serializer.WriteAttribute("long", StringView(longText));
        serializer.WriteAttribute("pool", "Hero"_intern);
        serializer.WriteAttribute("emptyPool", PoolString{});

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData())) << DescribeErrors(deserializer).c_str();

        String text = "stale";
        ASSERT_TRUE(deserializer.ReadAttribute("empty", text));
        EXPECT_TRUE(text.empty());

        ASSERT_TRUE(deserializer.ReadAttribute("utf8", text));
        EXPECT_EQ(text, String("h\xC3\xA9llo w\xC3\xB6rld \xE2\x9C\x93"));

        ASSERT_TRUE(deserializer.ReadAttribute("embeddedNul", text));
        EXPECT_EQ(text.size(), 3u) << "strings are length-prefixed, an embedded NUL does not end them";
        EXPECT_EQ(text[0], 'a');
        EXPECT_EQ(text[1], '\0');
        EXPECT_EQ(text[2], 'b');

        ASSERT_TRUE(deserializer.ReadAttribute("long", text));
        EXPECT_EQ(text, longText);

        PoolString pool;
        ASSERT_TRUE(deserializer.ReadAttribute("pool", pool));
        EXPECT_EQ(pool, "Hero"_intern);

        PoolString emptyPool = "stale"_intern;
        ASSERT_TRUE(deserializer.ReadAttribute("emptyPool", emptyPool));
        EXPECT_TRUE(emptyPool.Empty());

        EXPECT_FALSE(deserializer.HasErrors()) << DescribeErrors(deserializer).c_str();
    }

    namespace {
        /// The head of a pool section with no entries as version 3 writes it, for a hand-written expected stream. The hash function id is
        /// that of the program: it differs where `char` is unsigned, so the test stores it into the bytes instead of spelling it out
        void AppendEmptyPoolSection(ByteBuffer& stream) {
            const size_t at = stream.size();
            // clang-format off
            const ByteBuffer head = {
                0x00, 0x00, 0x00, 0x00,                                                         // pool section: 0 entries
                0x00, 0x00, 0x00, 0x00,                                                         //   0 bytes
                0x00, 0x00, 0x00, 0x00,                                                         //   hash function (stored below)
                0x00, 0x00, 0x00, 0x00,                                                         //   reserved
                0x15, 0x7C, 0x4A, 0x7F, 0xB9, 0x79, 0x37, 0x9E,                                 //   checksum of no bytes
            };
            // clang-format on
            stream.insert(stream.end(), head.begin(), head.end());
            BinaryFormat::Store<uint32_t>(stream.data() + at + 2 * sizeof(uint32_t), Details::PoolHashFunctionId());
        }
    }  // namespace

    TEST(ReflectionTest, BinaryWireFormat) {
        // The bytes are part of the file format: this test breaks when the layout changes by accident.
        {
            SCOPED_TRACE("scalars and an object");
            BinarySerializer serializer;
            serializer.WriteAttribute("a", int32_t{1});
            if (serializer.BeginObject("o")) {
                serializer.WriteAttribute("b", true);
                serializer.EndObject();
            }

            // clang-format off
            ByteBuffer expected = {
                'B', 'E', 'B', 'N', 0x03, 0x00,                                                 // magic, version 3
                0x47, 0x00, 0x00, 0x00,                                                         // payload size: 71
                0x03, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,                                 // name table: 3 names, 3 bytes of characters
                0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,         // name ends
                'a', 'b', 'o',                                                                  // 0 "a", 1 "b", 2 "o": sorted
            };
            // clang-format on
            AppendEmptyPoolSection(expected);
            // clang-format off
            const ByteBuffer entries = {
                0x06, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,                           // Int32 "a" = 1
                0x0D, 0x02, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,                           // Object "o", size 6
                0x01, 0x01, 0x00, 0x00, 0x00, 0x01,                                             //   Bool "b" = true
            };
            // clang-format on
            expected.insert(expected.end(), entries.begin(), entries.end());
            EXPECT_TRUE(serializer.GetData() == expected) << "unexpected bytes, size " << serializer.GetData().size();
        }
        {
            SCOPED_TRACE("array with a filled and an empty element");
            BinarySerializer serializer;
            size_t count = 2;
            if (serializer.BeginArray("x", "i", count)) {
                if (serializer.BeginArrayElement()) {
                    serializer.WriteAttribute("v", uint8_t{7});
                    serializer.EndArrayElement();
                }
                if (serializer.BeginArrayElement()) {
                    serializer.EndArrayElement();
                }
                serializer.EndArray();
            }

            // clang-format off
            ByteBuffer expected = {
                'B', 'E', 'B', 'N', 0x03, 0x00,                                                 // magic, version 3
                0x45, 0x00, 0x00, 0x00,                                                         // payload size: 69
                0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,                                 // name table: 2 names, 2 bytes of characters
                0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,                                 // name ends
                'v', 'x',                                                                       // 0 "v", 1 "x"
            };
            // clang-format on
            AppendEmptyPoolSection(expected);
            // clang-format off
            const ByteBuffer entries = {
                0x0E, 0x01, 0x00, 0x00, 0x00, 0x12, 0x00, 0x00, 0x00,                           // Array "x", size 18
                0x02, 0x00, 0x00, 0x00,                                                         // 2 elements
                0x06, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x07,                     // element 0 { UInt8 "v" = 7 }
                0x00, 0x00, 0x00, 0x00,                                                         // element 1 {}
            };
            // clang-format on
            expected.insert(expected.end(), entries.begin(), entries.end());
            EXPECT_TRUE(serializer.GetData() == expected) << "unexpected bytes, size " << serializer.GetData().size();
        }
    }

    // The version 2 bytes the writer wrote before version 3 stay readable: a save of a player may be one
    TEST(ReflectionTest, BinaryVersion2WireFormatIsStillRead) {
        // clang-format off
        const ByteBuffer v2 = {
            'B', 'E', 'B', 'N', 0x02, 0x00,                                                     // magic, version 2
            0x2F, 0x00, 0x00, 0x00,                                                             // payload size: 47
            0x03, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,                                     // table: 3 strings, 3 bytes of characters
            0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,             // string ends
            'a', 'b', 'o',                                                                      // 0 "a", 1 "b", 2 "o": sorted
            0x06, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,                               // Int32 "a" = 1
            0x0D, 0x02, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,                               // Object "o", size 6
            0x01, 0x01, 0x00, 0x00, 0x00, 0x01,                                                 //   Bool "b" = true
        };
        // clang-format on
        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(v2)) << DescribeErrors(deserializer).c_str();
        int32_t a = 0;
        EXPECT_TRUE(deserializer.ReadAttribute("a", a));
        EXPECT_EQ(a, 1);
        bool b = false;
        ASSERT_TRUE(deserializer.BeginObject("o"));
        EXPECT_TRUE(deserializer.ReadAttribute("b", b));
        EXPECT_TRUE(b);
    }

    TEST(ReflectionTest, BinaryEntriesAreMatchedByName) {
        BinarySerializer serializer;
        serializer.WriteAttribute("first", int32_t{1});
        serializer.WriteAttribute("second", int32_t{2});
        serializer.WriteAttribute("third", int32_t{3});

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

        // Reading in a different order than writing, and skipping an entry, works because entries are looked up by name
        int32_t third = 0;
        int32_t first = 0;
        ASSERT_TRUE(deserializer.ReadAttribute("third", third));
        ASSERT_TRUE(deserializer.ReadAttribute("first", first));
        EXPECT_EQ(third, 3);
        EXPECT_EQ(first, 1);
        EXPECT_FALSE(deserializer.HasErrors());
    }

    TEST(ReflectionTest, BinaryDuplicateNameLastWriteWins) {
        BinarySerializer serializer;
        serializer.WriteAttribute("x", int32_t{1});
        serializer.WriteAttribute("x", int32_t{2});
        if (serializer.BeginObject("o")) {
            serializer.WriteAttribute("a", int32_t{10});
            serializer.EndObject();
        }
        if (serializer.BeginObject("o")) {
            serializer.WriteAttribute("a", int32_t{20});
            serializer.EndObject();
        }

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

        int32_t x = 0;
        ASSERT_TRUE(deserializer.ReadAttribute("x", x));
        EXPECT_EQ(x, 2);

        ASSERT_TRUE(deserializer.BeginObject("o"));
        int32_t a = 0;
        ASSERT_TRUE(deserializer.ReadAttribute("a", a));
        EXPECT_EQ(a, 20);
        deserializer.EndObject();
    }

    TEST(ReflectionTest, BinaryScalarAndObjectMayShareAName) {
        BinarySerializer serializer;
        serializer.WriteAttribute("x", int32_t{5});
        if (serializer.BeginObject("x")) {
            serializer.WriteAttribute("inner", int32_t{6});
            serializer.EndObject();
        }

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

        int32_t scalar = 0;
        ASSERT_TRUE(deserializer.ReadAttribute("x", scalar));
        EXPECT_EQ(scalar, 5) << "scalar lookups skip objects";

        ASSERT_TRUE(deserializer.BeginObject("x"));
        int32_t inner = 0;
        ASSERT_TRUE(deserializer.ReadAttribute("inner", inner));
        EXPECT_EQ(inner, 6);
        deserializer.EndObject();
    }

    TEST(ReflectionTest, BinaryArrayCountIsTheNumberOfElementsWritten) {
        // Callers may announce a count and then skip elements (null pointers in a factory-backed vector)
        BinarySerializer serializer;
        size_t announcedCount = 5;
        ASSERT_TRUE(serializer.BeginArray("items", "item", announcedCount));
        for (int32_t i = 0; i < 2; ++i) {
            ASSERT_TRUE(serializer.BeginArrayElement());
            serializer.WriteAttribute("value", i + 100);
            serializer.EndArrayElement();
        }
        serializer.EndArray();

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

        size_t count = 0;
        ASSERT_TRUE(deserializer.BeginArray("items", "item", count));
        EXPECT_EQ(count, 2u);

        for (int32_t i = 0; i < 2; ++i) {
            ASSERT_TRUE(deserializer.BeginArrayElement());
            int32_t value = 0;
            ASSERT_TRUE(deserializer.ReadAttribute("value", value));
            EXPECT_EQ(value, i + 100);
            deserializer.EndArrayElement();
        }
        EXPECT_FALSE(deserializer.BeginArrayElement()) << "there are only two elements";
        deserializer.EndArray();
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReflectionTest, BinaryErrorReporting) {
        BinarySerializer serializer;
        if (serializer.BeginObject("outer")) {
            if (serializer.BeginObject("inner")) {
                serializer.WriteAttribute("present", int32_t{1});
                serializer.EndObject();
            }
            size_t count = 2;
            if (serializer.BeginArray("items", "item", count)) {
                for (int32_t i = 0; i < 2; ++i) {
                    if (serializer.BeginArrayElement()) {
                        serializer.WriteAttribute("value", i);
                        serializer.EndArrayElement();
                    }
                }
                serializer.EndArray();
            }
            serializer.EndObject();
        }

        // Read() reports a missing entry with its full path
        {
            SCOPED_TRACE("missing entry inside nested objects");
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

            ASSERT_TRUE(deserializer.BeginObject("outer"));
            ASSERT_TRUE(deserializer.BeginObject("inner"));
            int32_t missing = 0;
            EXPECT_FALSE(deserializer.Read("nonExistentField", missing));
            deserializer.EndObject();
            deserializer.EndObject();

            ASSERT_TRUE(deserializer.HasErrors());
            ASSERT_EQ(deserializer.GetErrors().size(), 1u);
            EXPECT_STREQ(deserializer.GetErrors()[0].path.c_str(), "outer.inner.nonExistentField");
            EXPECT_STREQ(deserializer.GetErrors()[0].errorMessage.c_str(), "Element not found");
        }

        // Array elements show their index in the path
        {
            SCOPED_TRACE("missing entry inside an array element");
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

            ASSERT_TRUE(deserializer.BeginObject("outer"));
            size_t count = 0;
            ASSERT_TRUE(deserializer.BeginArray("items", "item", count));
            ASSERT_EQ(count, 2u);
            for (size_t i = 0; i < count; ++i) {
                ASSERT_TRUE(deserializer.BeginArrayElement());
                if (i == 1) {
                    int32_t missing = 0;
                    EXPECT_FALSE(deserializer.Read("missing", missing));
                }
                deserializer.EndArrayElement();
            }
            deserializer.EndArray();
            deserializer.EndObject();

            ASSERT_EQ(deserializer.GetErrors().size(), 1u);
            EXPECT_STREQ(deserializer.GetErrors()[0].path.c_str(), "outer.items[1].missing");
        }

        // ReadAttribute() and BeginObject() stay silent: the field may be optional
        {
            SCOPED_TRACE("optional lookups");
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

            int32_t value = 42;
            EXPECT_FALSE(deserializer.ReadAttribute("nope", value));
            EXPECT_EQ(value, 42) << "a failed read leaves the target untouched";
            EXPECT_FALSE(deserializer.BeginObject("nope"));
            size_t count = 0;
            EXPECT_FALSE(deserializer.BeginArray("nope", "item", count));
            EXPECT_FALSE(deserializer.HasErrors());
        }
    }
#pragma GCC diagnostic pop

    TEST(ReflectionTest, BinaryTypeMismatchIsReported) {
        BinarySerializer serializer;
        serializer.WriteAttribute("number", int32_t{7});
        serializer.WriteAttribute("text", StringView("seven"));

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

        float asFloat = 1.0f;
        EXPECT_FALSE(deserializer.ReadAttribute("number", asFloat));
        EXPECT_EQ(asFloat, 1.0f) << "a failed read leaves the target untouched";

        int64_t asInt64 = 1;
        EXPECT_FALSE(deserializer.ReadAttribute("number", asInt64)) << "widening is not implicit";

        int32_t asInt32 = 1;
        EXPECT_FALSE(deserializer.ReadAttribute("text", asInt32));

        String asString = "unchanged";
        EXPECT_FALSE(deserializer.ReadAttribute("number", asString));
        EXPECT_EQ(asString, String("unchanged"));

        // Unlike a missing optional entry, a mismatch means the data is not what the reader expects: always an error
        ASSERT_EQ(deserializer.GetErrors().size(), 4u) << DescribeErrors(deserializer).c_str();
        for (const auto& error : deserializer.GetErrors()) {
            EXPECT_STREQ(error.errorMessage.c_str(), "Type mismatch");
        }

        // The entries themselves are intact
        int32_t number = 0;
        EXPECT_TRUE(deserializer.ReadAttribute("number", number));
        EXPECT_EQ(number, 7);
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReflectionTest, BinaryErrorsCanBeCleared) {
        BinarySerializer serializer;
        serializer.WriteAttribute("a", int32_t{1});

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData()));

        int32_t value = 0;
        EXPECT_FALSE(deserializer.Read("missing", value));
        EXPECT_TRUE(deserializer.HasErrors());

        deserializer.ClearErrors();
        EXPECT_FALSE(deserializer.HasErrors());
        EXPECT_TRUE(deserializer.GetErrors().empty());
    }
#pragma GCC diagnostic pop

    TEST(ReflectionTest, BinarySerializerRejectsMisplacedCalls) {
        // BeginArrayElement is only valid directly inside an array
        BinarySerializer serializer;
        EXPECT_FALSE(serializer.BeginArrayElement());
        ASSERT_TRUE(serializer.BeginObject("o"));
        EXPECT_FALSE(serializer.BeginArrayElement());
        serializer.EndObject();

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(serializer.GetData())) << "the misplaced calls must not corrupt the stream";
        EXPECT_TRUE(deserializer.BeginObject("o"));
    }

    TEST(ReflectionTest, BinaryHeaderOnlyStreamIsValid) {
        for (const uint16_t version : {BinaryFormat::LegacyVersion, BinaryFormat::TabledVersion}) {
            SCOPED_TRACE(version);
            const ByteBuffer empty = MakeStream(version, {});

            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(empty)) << DescribeErrors(deserializer).c_str();
            EXPECT_FALSE(deserializer.BeginObject("anything"));
            EXPECT_FALSE(deserializer.HasErrors());
        }

        const BinarySerializer untouched;
        BinaryDeserializer fromUntouched;
        EXPECT_TRUE(fromUntouched.LoadFromBuffer(untouched.GetData())) << "a serializer that wrote nothing still produces a loadable stream";
    }

    TEST(ReflectionTest, BinaryRejectsTruncatedStreams) {
        const ByteBuffer data = MakeRichDocument();
        ASSERT_GT(data.size(), BinaryFormat::HeaderSize);

        {
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(data)) << "the complete stream must load: " << DescribeErrors(deserializer).c_str();
        }

        // Every shorter prefix is invalid (the header carries the payload size), and none of them may crash
        for (size_t length = 0; length < data.size(); ++length) {
            SCOPED_TRACE(length);
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(data.data(), length));
            EXPECT_TRUE(deserializer.HasErrors());
            EXPECT_FALSE(deserializer.BeginObject("Doc")) << "a rejected stream exposes nothing";
        }
    }

    TEST(ReflectionTest, BinaryRejectsBadHeaders) {
        const ByteBuffer good = MakeRichDocument();
        {
            // Positive control: every case below differs from this stream by one change only
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(good)) << DescribeErrors(deserializer).c_str();
        }

        {
            SCOPED_TRACE("bad magic");
            ByteBuffer data = good;
            data[0] = 'X';
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(data));
            EXPECT_TRUE(deserializer.HasErrors());
        }
        {
            SCOPED_TRACE("unsupported version");
            ByteBuffer data = good;
            data[4] = static_cast<uint8_t>(BinaryFormat::CurrentVersion + 1);
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(data));
            EXPECT_TRUE(deserializer.HasErrors());
        }
        {
            SCOPED_TRACE("payload size larger than the data");
            ByteBuffer data = good;
            PatchU32(data, BinaryFormat::PayloadSizeOffset, static_cast<uint32_t>(data.size()));
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(data));
        }
        {
            SCOPED_TRACE("payload size smaller than the data");
            ByteBuffer data = good;
            PatchU32(data, BinaryFormat::PayloadSizeOffset, 1);
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(data));
        }
        {
            SCOPED_TRACE("trailing byte");
            ByteBuffer data = good;
            data.push_back(0);
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(data));
        }
        {
            SCOPED_TRACE("no data");
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(nullptr, 0));
            EXPECT_TRUE(deserializer.HasErrors());
        }
    }

    TEST(ReflectionTest, BinaryRejectsCorruptStructure) {
        // Streams with a valid header and a payload that is broken in one specific way
        struct Case {
            const char* description;
            ByteBuffer data;
        };

        const uint8_t a = kNameA;
        const uint8_t o = kNameO;
        const uint8_t s = kNameS;
        const uint8_t x = kNameX;
        constexpr uint16_t v1 = BinaryFormat::LegacyVersion;
        constexpr uint16_t v2 = BinaryFormat::TabledVersion;

        const Case legacyCases[] = {
            {"unknown tag", MakeStream(v1, {0xFF, 0x01, 0x00, 'a', 0x00, 0x00, 0x00, 0x00})},
            {"tag zero", MakeStream(v1, {0x00, 0x01, 0x00, 'a', 0x00, 0x00, 0x00, 0x00})},
            {"entry header cut short", MakeStream(v1, {0x06})},
            {"name longer than the data", MakeStream(v1, {0x06, 0xFF, 0xFF, 'a'})},
            {"scalar payload cut short", MakeStream(v1, {0x06, 0x01, 0x00, 'a', 0x01, 0x00})},
            {"string longer than the data", MakeStream(v1, {0x0C, 0x01, 0x00, 's', 0xFF, 0xFF, 0xFF, 0x7F})},
            {"object larger than the data", MakeStream(v1, {0x0D, 0x01, 0x00, 'o', 0x10, 0x00, 0x00, 0x00})},
            {"object holding a broken entry", MakeStream(v1, {0x0D, 0x01, 0x00, 'o', 0x01, 0x00, 0x00, 0x00, 0x06})},
            {"array without a count", MakeStream(v1, {0x0E, 0x01, 0x00, 'x', 0x00, 0x00, 0x00, 0x00})},
            {"array count larger than the data", MakeStream(v1, {0x0E, 0x01, 0x00, 'x', 0x04, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x7F})},
            {"array element larger than the array", MakeStream(v1, {0x0E, 0x01, 0x00, 'x', 0x08, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00})},
            {"array with bytes after its elements", MakeStream(v1, {0x0E, 0x01, 0x00, 'x', 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xAA})},
        };

        const Case tabledCases[] = {
            {"unknown tag", MakeStream(v2, {0xFF, a, 0, 0, 0, 0x00, 0x00, 0x00, 0x00})},
            {"tag zero", MakeStream(v2, {0x00, a, 0, 0, 0, 0x00, 0x00, 0x00, 0x00})},
            {"entry header cut short", MakeStream(v2, {0x06, a, 0})},
            {"name index outside the table", MakeStream(v2, {0x06, 0x04, 0, 0, 0, 0x01, 0x00, 0x00, 0x00})},
            {"scalar payload cut short", MakeStream(v2, {0x06, a, 0, 0, 0, 0x01, 0x00})},
            {"pool string index outside the table", MakeStream(v2, {0x0F, a, 0, 0, 0, 0x04, 0x00, 0x00, 0x00})},
            {"pool string payload cut short", MakeStream(v2, {0x0F, a, 0, 0, 0, 0x01, 0x00})},
            {"string longer than the data", MakeStream(v2, {0x0C, s, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0x7F})},
            {"object larger than the data", MakeStream(v2, {0x0D, o, 0, 0, 0, 0x10, 0x00, 0x00, 0x00})},
            {"object holding a broken entry", MakeStream(v2, {0x0D, o, 0, 0, 0, 0x01, 0x00, 0x00, 0x00, 0x06})},
            {"array without a count", MakeStream(v2, {0x0E, x, 0, 0, 0, 0x00, 0x00, 0x00, 0x00})},
            {"array count larger than the data", MakeStream(v2, {0x0E, x, 0, 0, 0, 0x04, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x7F})},
            {"array element larger than the array", MakeStream(v2, {0x0E, x, 0, 0, 0, 0x08, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00})},
            {"array with bytes after its elements", MakeStream(v2, {0x0E, x, 0, 0, 0, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xAA})},
        };

        for (const Case& testCase : legacyCases) {
            SCOPED_TRACE(Format("version 1: {}", testCase.description));
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(testCase.data));
            EXPECT_TRUE(deserializer.HasErrors());
        }
        for (const Case& testCase : tabledCases) {
            SCOPED_TRACE(Format("version 2: {}", testCase.description));
            BinaryDeserializer deserializer;
            EXPECT_FALSE(deserializer.LoadFromBuffer(testCase.data));
            EXPECT_TRUE(deserializer.HasErrors());
        }

        // Positive controls: the same shapes, well-formed, load
        const ByteBuffer controls[] = {
            MakeStream(v1, {0x06, 0x01, 0x00, 'a', 0x01, 0x00, 0x00, 0x00}),
            MakeStream(v1, {0x0D, 0x01, 0x00, 'o', 0x08, 0x00, 0x00, 0x00, 0x06, 0x01, 0x00, 'a', 0x01, 0x00, 0x00, 0x00}),
            MakeStream(v1, {0x0E, 0x01, 0x00, 'x', 0x08, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}),
            MakeStream(v2, {0x06, a, 0, 0, 0, 0x01, 0x00, 0x00, 0x00}),
            MakeStream(v2, {0x0F, a, 0, 0, 0, s, 0, 0, 0}),
            MakeStream(v2, {0x0D, o, 0, 0, 0, 0x09, 0x00, 0x00, 0x00, 0x06, a, 0, 0, 0, 0x01, 0x00, 0x00, 0x00}),
            MakeStream(v2, {0x0E, x, 0, 0, 0, 0x08, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}),
        };
        for (const ByteBuffer& data : controls) {
            BinaryDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromBuffer(data)) << DescribeErrors(deserializer).c_str();
        }
    }

    TEST(ReflectionTest, BinaryLimitsNestingDepth) {
        const auto saveNested = [](size_t depth) {
            BinarySerializer serializer;
            for (size_t i = 0; i < depth; ++i) {
                serializer.BeginObject("n");
            }
            for (size_t i = 0; i < depth; ++i) {
                serializer.EndObject();
            }
            return serializer.GetData();
        };

        BinaryDeserializer atLimit;
        EXPECT_TRUE(atLimit.LoadFromBuffer(saveNested(BinaryFormat::MaxDepth))) << DescribeErrors(atLimit).c_str();

        BinaryDeserializer beyondLimit;
        EXPECT_FALSE(beyondLimit.LoadFromBuffer(saveNested(BinaryFormat::MaxDepth + 1)));

        // A hostile depth must be rejected without exhausting the stack
        BinaryDeserializer hostile;
        EXPECT_FALSE(hostile.LoadFromBuffer(saveNested(20000)));
    }

    TEST(ReflectionTest, BinaryByteMutationsNeverCrash) {
        const ByteBuffer good = MakeRichDocument();

        size_t rejected = 0;
        size_t accepted = 0;
        for (size_t position = 0; position < good.size(); ++position) {
            for (const uint8_t mask : {uint8_t{0x00}, uint8_t{0xFF}, uint8_t{0x55}}) {
                ByteBuffer data = good;
                data[position] = (mask == 0x55) ? static_cast<uint8_t>(data[position] ^ mask) : mask;

                BinaryDeserializer deserializer;
                if (deserializer.LoadFromBuffer(data)) {
                    ++accepted;
                    ReadRichDocument(deserializer);  // an accepted stream must be safe to read
                } else {
                    ++rejected;
                    EXPECT_TRUE(deserializer.HasErrors());
                }
            }
        }

        EXPECT_GT(rejected, 0u) << "corrupting the header must be detected";
        EXPECT_GT(accepted, 0u) << "changing a value byte keeps the stream structurally valid";
    }

    TEST(ReflectionTest, BinaryDeserializerCanBeReused) {
        const ByteBuffer good = MakeRichDocument();

        BinaryDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromBuffer(good));
        ASSERT_TRUE(deserializer.BeginObject("Doc"));  // leave the scope open on purpose

        // A failed load drops the previous stream
        EXPECT_FALSE(deserializer.LoadFromBuffer(good.data(), good.size() - 1));
        EXPECT_FALSE(deserializer.BeginObject("Doc"));

        // A later successful load starts at the root again
        ASSERT_TRUE(deserializer.LoadFromBuffer(good));
        EXPECT_TRUE(deserializer.BeginObject("Doc"));
    }

    TEST(ReflectionTest, BinaryFileRoundTrip) {
        TestData::SavedGameState original;
        original.player.health = 33;
        original.player.name = "Persistent"_intern;
        original.inventory.gold = 12;
        original.level = 5;

        BinarySerializer serializer;
        if (serializer.BeginObject("Save")) {
            Ser::Save(serializer, original, "state");
            serializer.EndObject();
        }

        const Path path = TestTempPath("BagiEngineTests_BinaryFileRoundTrip");
        ASSERT_TRUE(serializer.SaveToFile(path));

        TestData::SavedGameState loaded;
        {
            BinaryDeserializer deserializer;
            const bool loadedOk = deserializer.LoadFromFile(path);
            RemoveFileIfPresent(path);

            ASSERT_TRUE(loadedOk) << DescribeErrors(deserializer).c_str();
            ASSERT_TRUE(deserializer.BeginObject("Save"));
            Ser::Load(deserializer, loaded, "state");
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors()) << DescribeErrors(deserializer).c_str();
        }

        ExpectPlayersEqual(loaded.player, original.player);
        EXPECT_EQ(loaded.inventory.gold, original.inventory.gold);
        EXPECT_EQ(loaded.level, original.level);
    }

    TEST(ReflectionTest, BinaryFileErrors) {
        const Path missing = TestTempPath("BagiEngineTests_DoesNotExist");
        RemoveFileIfPresent(missing);

        BinaryDeserializer deserializer;
        EXPECT_FALSE(deserializer.LoadFromFile(missing));
        EXPECT_TRUE(deserializer.HasErrors());

        // A file that is not a binary stream is rejected like a corrupt buffer
        const Path garbage = TestTempPath("BagiEngineTests_Garbage");
        WriteFile(garbage, "this is definitely not a BagiEngine binary stream");
        BinaryDeserializer fromGarbage;
        const bool loaded = fromGarbage.LoadFromFile(garbage);
        RemoveFileIfPresent(garbage);
        EXPECT_FALSE(loaded);
        EXPECT_TRUE(fromGarbage.HasErrors());
    }

    TEST(ReflectionTest, BinarySaveToFileMakesTheFolderAndReplacesTheFileWhole) {
        const Path folder = TestTempPath("BagiEngineTests_BinarySaveToFileFolder");
        const Path path = folder / "inner" / "file.bin";
        RemoveDirectory(folder);

        const auto fill = [](BinarySerializer& serializer, int32_t level) {
            if (serializer.BeginObject("Save")) {
                serializer.WriteAttribute("level", level);
                serializer.EndObject();
            }
        };
        BinarySerializer first;
        BinarySerializer second;
        fill(first, 1);
        fill(second, 2);
        ASSERT_TRUE(first.SaveToFile(path));
        ASSERT_TRUE(second.SaveToFile(path));

        const Vector<uint8_t> expected = second.GetData();
        const Vector<uint8_t> onDisk = ReadFileBytes(path);
        RemoveDirectory(folder);
        EXPECT_EQ(onDisk, expected);
    }

    TEST(ReflectionTest, BinarySaveToFileFailsWhenAFileIsInTheWay) {
        const Path blocker = TestTempPath("BagiEngineTests_BinarySaveToFileBlocker");
        WriteFile(blocker, "x");
        const BinarySerializer serializer;
        const bool saved = serializer.SaveToFile(blocker / "file.bin");
        RemoveFileIfPresent(blocker);
        EXPECT_FALSE(saved);
    }

    TEST(ReflectionTest, MethodReflection) {
        int methodCount = 0;
        Vector<StringView> methodNames;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        ForEachMethod<TestData::Player>([&](auto& method) {
            methodCount++;
            methodNames.push_back(method.name);
        });
#pragma GCC diagnostic pop

        EXPECT_EQ(methodCount, 4) << "ForEachMethod should visit every reflected method";

        const auto hasName = [&methodNames](StringView expected) { return eastl::find(methodNames.begin(), methodNames.end(), expected) != methodNames.end(); };
        EXPECT_TRUE(hasName("TakeDamage"));
        EXPECT_TRUE(hasName("Heal"));
        EXPECT_TRUE(hasName("IsDead"));
        EXPECT_TRUE(hasName("GetHealthPercent"));

        TestData::Player player;
        player.health = 100;
        player.isAlive = true;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        const int32_t remaining = InvokeMethod<int32_t>(player, "TakeDamage", 30);
        EXPECT_EQ(remaining, 70);
        EXPECT_EQ(player.health, 70) << "health after TakeDamage";

        InvokeMethod<void>(player, "Heal", 20);
#pragma GCC diagnostic pop
        EXPECT_EQ(player.health, 90) << "health after Heal";

        // IsDead and GetHealthPercent are const methods, so they are checked by a direct call
        EXPECT_FALSE(player.IsDead());
        EXPECT_EQ(player.GetHealthPercent(), 90.0f);
    }

    TEST(ReflectionTest, MapSerialization) {
        Map<String, int32_t> original;
        original["charlie"] = 3;
        original["alpha"] = 1;
        original["bravo"] = 2;

        const String xml = SaveToXml("MapTest", "scores", original);

        Map<String, int32_t> loaded;
        ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "MapTest", "scores", loaded));

        ASSERT_EQ(loaded.size(), original.size());
        for (const auto& [k, v] : original) {
            auto it = loaded.find(k);
            ASSERT_TRUE(it != loaded.end()) << "map entry '" << k.c_str() << "' is missing";
            EXPECT_EQ(it->second, v) << "map entry '" << k.c_str() << "'";
        }
    }

    TEST(ReflectionTest, FixedVectorSerialization) {
        SmallVector<int32_t, 8> original;
        original.push_back(10);
        original.push_back(20);
        original.push_back(30);

        const String xml = SaveToXml("FVTest", "values", original);

        SmallVector<int32_t, 8> loaded;
        ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "FVTest", "values", loaded));

        ASSERT_EQ(loaded.size(), original.size());
        for (size_t i = 0; i < original.size(); ++i) {
            EXPECT_EQ(loaded[i], original[i]) << "fixed_vector[" << i << "]";
        }
    }

    TEST(ReflectionTest, ArraySerialization) {
        {
            SCOPED_TRACE("eastl::array");
            const Array<float, 3> original = {1.0f, 2.5f, 3.75f};
            const String xml = SaveToXml("ArrTest", "values", original);

            Array<float, 3> loaded = {};
            ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "ArrTest", "values", loaded));

            for (size_t i = 0; i < 3; ++i) {
                EXPECT_EQ(loaded[i], original[i]) << "index " << i;
            }
        }

        // Partial load: the XML has fewer elements than the array size
        {
            SCOPED_TRACE("partial load");
            const Array<int32_t, 2> small = {7, 8};
            const String xml = SaveToXml("PartialArr", "values", small);

            Array<int32_t, 4> loaded = {99, 99, 99, 99};
            ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "PartialArr", "values", loaded));

            EXPECT_EQ(loaded[0], 7);
            EXPECT_EQ(loaded[1], 8);
            EXPECT_EQ(loaded[2], 0) << "elements missing from the XML are value-initialized";
            EXPECT_EQ(loaded[3], 0) << "elements missing from the XML are value-initialized";
        }
    }

    TEST(ReflectionTest, PairSerialization) {
        {
            SCOPED_TRACE("eastl::pair");
            const Pair<int32_t, String> original = {42, String("hello")};
            const String xml = SaveToXml("PairTest", "entry", original);

            Pair<int32_t, String> loaded = {0, String{}};
            ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "PairTest", "entry", loaded));

            EXPECT_EQ(loaded.first, original.first);
            EXPECT_EQ(loaded.second, original.second);
        }
    }

    TEST(ReflectionTest, OptionalSerialization) {
        {
            SCOPED_TRACE("Optional with value");
            const Optional<int32_t> original = 77;
            const String xml = SaveToXml("OptTest", "value", original);

            Optional<int32_t> loaded;
            ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "OptTest", "value", loaded));

            ASSERT_TRUE(loaded.has_value());
            EXPECT_EQ(*loaded, 77);
        }

        {
            SCOPED_TRACE("Optional without value");
            const Optional<int32_t> original;
            const String xml = SaveToXml("OptEmptyTest", "value", original);

            Optional<int32_t> loaded = 55;  // pre-set to non-null to verify the reset
            ASSERT_NO_FATAL_FAILURE(LoadFromXml(xml, "OptEmptyTest", "value", loaded));

            EXPECT_FALSE(loaded.has_value()) << "should be nullopt after loading an absent key";
        }
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReflectionTest, ErrorReporting) {
        // Nested structure: root > player > inventory. Read a field that doesn't exist inside inventory.
        constexpr StringView xml = R"(
            <root>
              <player>
                <inventory gold="50"/>
              </player>
            </root>
        )";

        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(xml)) << "Failed to load error-reporting XML";

        // Read() reports errors; ReadAttribute() does not for missing attributes
        if (deserializer.BeginObject("player")) {
            if (deserializer.BeginObject("inventory")) {
                int32_t missing = 0;
                deserializer.Read("nonExistentField", missing);
                deserializer.EndObject();
            }
            deserializer.EndObject();
        }

        ASSERT_TRUE(deserializer.HasErrors()) << "Expected errors but none were reported";

        const auto& errors = deserializer.GetErrors();
        ASSERT_FALSE(errors.empty());
        const String pathStr = errors[0].path.c_str();

        EXPECT_NE(pathStr.find("player"), String::npos) << "error path '" << pathStr.c_str() << "'";
        EXPECT_NE(pathStr.find("inventory"), String::npos) << "error path '" << pathStr.c_str() << "'";
    }
#pragma GCC diagnostic pop

    namespace {

        /// The pointee of a list that no factory fills
        struct ListedItem : RefCounted {
            int32_t amount = 0;

            void Serialize(ISerializer& s) const {
                Ser::Save(s, amount, "amount");
            }

            void Deserialize(IDeserializer& d) {
                Ser::Load(d, amount, "amount");
            }
        };

        template <typename Map>
        void ExpectFirstOfADuplicateKeyIsKept(DiagnosticsMode mode, size_t expectedFindings) {
            XmlDeserializer deserializer;
            deserializer.SetDiagnostics(mode);
            ASSERT_TRUE(deserializer.LoadFromString(R"(<Root><items><entry key="a" value="1"/><entry key="a" value="2"/></items></Root>)"));
            Map loaded;
            ASSERT_TRUE(Ser::Load(deserializer, loaded, "items"));

            ASSERT_EQ(loaded.size(), 1u);
            EXPECT_EQ(loaded.begin()->second, 1);
            EXPECT_FALSE(deserializer.HasErrors()) << DescribeErrors(deserializer).c_str();
            ASSERT_EQ(deserializer.GetWarnings().size(), expectedFindings);
            if (expectedFindings > 0) {
                EXPECT_NE(deserializer.GetWarnings()[0].path.find("items[1]"), String::npos) << deserializer.GetWarnings()[0].path.c_str();
            }
        }

    }  // namespace

    TEST(ReflectionTest, ANullElementOfAPointerListDoesNotComeBackAsAnObject) {
        constexpr int32_t kAmount = 7;
        IntrusivePtr<ListedItem> item = New<ListedItem>();
        item->amount = kAmount;
        Vector<IntrusivePtr<ListedItem>> original;
        original.push_back({});
        original.push_back(item);
        original.push_back({});

        Vector<IntrusivePtr<ListedItem>> fromXml;
        ASSERT_NO_FATAL_FAILURE(LoadFromXml(SaveToXml("Root", "items", original), "Root", "items", fromXml));
        Vector<IntrusivePtr<ListedItem>> fromBinary;
        ASSERT_NO_FATAL_FAILURE(LoadFromBinary(SaveToBinary("Root", "items", original), "Root", "items", fromBinary));

        for (const auto* loaded : {&fromXml, &fromBinary}) {
            ASSERT_EQ(loaded->size(), 1u);
            ASSERT_TRUE(loaded->front());
            EXPECT_EQ(loaded->front()->amount, kAmount);
        }
    }

    TEST(ReflectionTest, StructElementsPastTheFilesCountAreReset) {
        const Array<TestData::Inventory, 1> shortList = {TestData::Inventory{}};
        const Array<TestData::Inventory, 3> stale = [] {
            Array<TestData::Inventory, 3> items;
            for (TestData::Inventory& inventory : items) {
                inventory.gold = 99;
            }
            return items;
        }();

        Array<TestData::Inventory, 3> fromXml = stale;
        ASSERT_NO_FATAL_FAILURE(LoadFromXml(SaveToXml("Root", "items", shortList), "Root", "items", fromXml));
        Array<TestData::Inventory, 3> fromBinary = stale;
        ASSERT_NO_FATAL_FAILURE(LoadFromBinary(SaveToBinary("Root", "items", shortList), "Root", "items", fromBinary));

        for (const auto* loaded : {&fromXml, &fromBinary}) {
            EXPECT_EQ((*loaded)[1].gold, 0);
            EXPECT_EQ((*loaded)[2].gold, 0);
        }
    }

    TEST(ReflectionTest, ADuplicateMapKeyKeepsTheFirstEntryAndIsAFinding) {
        ExpectFirstOfADuplicateKeyIsKept<HashMap<String, int32_t>>(DiagnosticsMode::Warn, 1);
        ExpectFirstOfADuplicateKeyIsKept<Map<String, int32_t>>(DiagnosticsMode::Warn, 1);
        ExpectFirstOfADuplicateKeyIsKept<FixedHashMap<String, int32_t, 1, 2, false>>(DiagnosticsMode::Warn, 1);
        ExpectFirstOfADuplicateKeyIsKept<HashMap<String, int32_t>>(DiagnosticsMode::Off, 0);
    }

}  // namespace BECore::Tests
