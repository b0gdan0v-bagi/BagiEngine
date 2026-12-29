// JsonDeserializer (Control/JsonDeserializer.h): the round trip with JsonStreamSerializer, strict values, paths of errors, unknown keys, limits.
// The generated code of the test types is included in TypeRegistryTest.cpp, FuzzProbeAccess.cpp and FactoryInitializeTest.cpp; here the types
// are used through their headers.

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/FactoryInitializeTest.h>
#include <BECore/FuzzProbe.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/TypeRegistryTest.h>
#include <BECore/UI/UIBoxStyle.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UITextEffects.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/SerializedText.h>
#include <Common/TestText.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace RegistryTestData;
    using FuzzProbeData::ProbeNode;
    using FuzzProbeData::ProbeState;

    namespace {

        /// "path: message" of every error, one per line
        String ErrorsText(const IDeserializer& reader) {
            String text;
            for (const DeserializeError& error : reader.GetErrors()) {
                text += error.path;
                text += ": ";
                text += error.errorMessage;
                text += '\n';
            }
            return text;
        }

        String WarningsText(const IDeserializer& reader) {
            String text;
            for (const DeserializeError& warning : reader.GetWarnings()) {
                text += warning.path;
                text += ": ";
                text += warning.errorMessage;
                text += '\n';
            }
            return text;
        }

        /// Loads `{"k": <valueJson>}` into @p value as the field `k`; true when the load answered true
        template <typename T>
        bool LoadK(StringView valueJson, T& value, String& errors) {
            const String doc = Format("{{\"k\":{}}}", valueJson);
            JsonDeserializer reader;
            EXPECT_TRUE(reader.Load(doc)) << doc.c_str();
            const bool loaded = Ser::Load(reader, value, "k");
            errors = ErrorsText(reader);
            return loaded;
        }

        /// A refused value: false, one error `k: <message>`, and the target as it was
        template <typename T>
        void ExpectRefused(StringView valueJson, T initial, StringView message) {
            T value = initial;
            String errors;
            EXPECT_FALSE(LoadK(valueJson, value, errors)) << String(valueJson).c_str();
            EXPECT_EQ(errors, Format("k: {}\n", message)) << String(valueJson).c_str();
            EXPECT_EQ(value, initial) << String(valueJson).c_str();
        }

        template <typename T>
        void ExpectLoaded(StringView valueJson, const T& expected) {
            T value{};
            String errors;
            EXPECT_TRUE(LoadK(valueJson, value, errors)) << String(valueJson).c_str() << ": " << errors.c_str();
            EXPECT_TRUE(errors.empty()) << errors.c_str();
            EXPECT_EQ(value, expected) << String(valueJson).c_str();
        }

        RegAllKinds MakeFilledAllKinds() {
            RegAllKinds all;
            all.flag = true;
            all.tiny = -8;
            all.word = -1600;
            all.count = 3;
            all.big = std::numeric_limits<int64_t>::min();
            all.utiny = 200;
            all.uword = 60000;
            all.ucount = 4000000000u;
            all.ubig = std::numeric_limits<uint64_t>::max();
            all.ratio = 0.1f;
            all.precise = 0.1;
            all.text = "t \"q\"";
            all.fixedText = "abc";
            all.name = "n"_intern;
            all.mode = RegMode::Auto;
            all.inner.value = 5;
            all.inner.label = "in";
            all.items = {1, 2};
            all.smallItems = {3};
            all.fixedItems = {4, 5};
            all.pairOfInts = {6, 7};
            all.table["a"] = 1;
            all.table["b"] = 2;
            all.fixedTable["x"] = 9;
            all.ordered[1] = "o";
            all.maybe = 7;
            all.entry = {8, "e"};
            all.choice = String("c");
            all.node = New<RegNode>();
            all.node->id = 3;
            RegInner first;
            first.value = 1;
            first.label = "p";
            RegInner second;
            second.value = 2;
            second.label = "q";
            all.inners = {first, second};
            return all;
        }

    }  // namespace

    // -------------------------------------------------------------------------
    // Round trips
    // -------------------------------------------------------------------------

    TEST(JsonDeserializerTest, EveryKindOfAClassSurvivesTheRoundTrip) {
        const RegAllKinds all = MakeFilledAllKinds();
        const String document = SerializedText(all);

        RegAllKinds loaded;
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        loaded.Deserialize(reader);

        EXPECT_TRUE(reader.GetErrors().empty()) << ErrorsText(reader).c_str();
        EXPECT_EQ(SerializedText(loaded), SerializedText(all));
        EXPECT_EQ(loaded.big, std::numeric_limits<int64_t>::min());
        EXPECT_EQ(loaded.ubig, std::numeric_limits<uint64_t>::max());
        EXPECT_EQ(loaded.ratio, 0.1f);
        EXPECT_EQ(loaded.precise, 0.1);
        ASSERT_TRUE(loaded.node);
        EXPECT_EQ(loaded.node->id, 3);
    }

    TEST(JsonDeserializerTest, TheProbeStateSurvivesTheRoundTrip) {
        const ProbeState state = Fuzz::MakeFilledProbe();
        const String document = SerializedText(state);

        ProbeState loaded;
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        loaded.Deserialize(reader);

        EXPECT_TRUE(reader.GetErrors().empty()) << ErrorsText(reader).c_str();
        EXPECT_EQ(Fuzz::DigestProbe(loaded), Fuzz::DigestProbe(state));
    }

    TEST(JsonDeserializerTest, AFactoryListSurvivesTheRoundTrip) {
        NoHookProbeList list;
        IntrusivePtr<NoHookProbeImpl> item = New<NoHookProbeImpl>();
        item->value = 11;
        list.items.push_back(item);
        const String document = SerializedText(list);

        NoHookProbeList loaded;
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        loaded.Deserialize(reader);

        EXPECT_TRUE(reader.GetErrors().empty()) << ErrorsText(reader).c_str();
        ASSERT_EQ(loaded.items.size(), 1u);
        EXPECT_EQ(loaded.items[0]->GetValue(), 11);
    }

    TEST(JsonDeserializerTest, ASceneNodeWithComponentsLoadsAsFromXml) {
        const String document = R"({"name":"Box","components":[{"type":"TransformComponent","x":1.5},{"type":"ClickableComponent","actionName":"go"}]})";
        XmlDeserializer xml;
        ASSERT_TRUE(xml.LoadFromString(R"(<node name="Box"><components><component type="TransformComponent" x="1.5"/><component type="ClickableComponent" actionName="go"/></components></node>)"));

        const IntrusivePtr<SceneNode> fromJson = TypeRegistry::GetInstance().CreateAs<SceneNode>("SceneNode");
        const IntrusivePtr<SceneNode> fromXml = TypeRegistry::GetInstance().CreateAs<SceneNode>("SceneNode");
        ASSERT_TRUE(fromJson);
        ASSERT_TRUE(fromXml);
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        reader.SetDiagnostics(DiagnosticsMode::Warn);
        fromJson->Deserialize(reader);
        reader.FinishLoad();
        fromXml->Deserialize(xml);

        EXPECT_TRUE(reader.GetErrors().empty()) << ErrorsText(reader).c_str();
        EXPECT_TRUE(reader.GetWarnings().empty()) << WarningsText(reader).c_str();
        ASSERT_EQ(fromJson->GetComponents().size(), 2u);
        EXPECT_EQ(fromJson->GetComponents()[0]->GetTypeMeta().typeName, "TransformComponent");
        EXPECT_EQ(fromJson->GetComponents()[1]->GetTypeMeta().typeName, "ClickableComponent");
        EXPECT_EQ(SerializedText(*fromJson), SerializedText(*fromXml));
    }

    TEST(JsonDeserializerTest, AListElementIsReadAsAScalarOrAsAnObjectWithValue) {
        ProbeState state;
        const String document = R"({"numbers":[1,{"value":2},3],"words":["a",{"value":"b"}]})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        state.Deserialize(reader);

        EXPECT_TRUE(reader.GetErrors().empty()) << ErrorsText(reader).c_str();
        EXPECT_EQ(state.numbers, (Vector<int32_t>{1, 2, 3}));
        EXPECT_EQ(state.words, (Vector<String>{"a", "b"}));
    }

    TEST(JsonDeserializerTest, AMissingMemberIsNoError) {
        ProbeState state;
        const String document = "{}";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        state.Deserialize(reader);

        EXPECT_FALSE(reader.HasErrors());
        EXPECT_EQ(Fuzz::DigestProbe(state), Fuzz::DigestProbe(ProbeState{}));
        EXPECT_FALSE(reader.HasKey("flag"));
    }

// Pins the deprecated form until it is removed
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(JsonDeserializerTest, TheDeprecatedReadOfAMissingKeyIsNoError) {
        const String document = R"({"present":7})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        int32_t value = 5;
        EXPECT_FALSE(reader.Read("missing", value));
        EXPECT_FALSE(reader.HasErrors());
        EXPECT_EQ(value, 5);
        EXPECT_TRUE(reader.Read("present", value));
        EXPECT_EQ(value, 7);
    }
#pragma GCC diagnostic pop

    // -------------------------------------------------------------------------
    // Strict values
    // -------------------------------------------------------------------------

    TEST(JsonDeserializerTest, StrictValuesAreAlwaysOn) {
        const String document = "{}";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        EXPECT_TRUE(reader.IsStrictValues());
        reader.SetStrictValues(false);
        EXPECT_TRUE(reader.IsStrictValues());
    }

    TEST(JsonDeserializerTest, ValuesOfTheRightKindAndRangeAreRead) {
        ExpectLoaded<bool>("true", true);
        ExpectLoaded<int8_t>("-128", std::numeric_limits<int8_t>::min());
        ExpectLoaded<uint8_t>("255", std::numeric_limits<uint8_t>::max());
        ExpectLoaded<int16_t>("-1600", -1600);
        ExpectLoaded<uint16_t>("65535", std::numeric_limits<uint16_t>::max());
        ExpectLoaded<int32_t>("-2147483648", std::numeric_limits<int32_t>::min());
        ExpectLoaded<uint32_t>("4294967295", std::numeric_limits<uint32_t>::max());
        ExpectLoaded<int64_t>("-9223372036854775808", std::numeric_limits<int64_t>::min());
        ExpectLoaded<int64_t>("9223372036854775807", std::numeric_limits<int64_t>::max());
        ExpectLoaded<uint64_t>("18446744073709551615", std::numeric_limits<uint64_t>::max());
        ExpectLoaded<uint64_t>("9223372036854775808", uint64_t{1} << 63);
        ExpectLoaded<float>("0.1", 0.1f);
        ExpectLoaded<float>("3", 3.0f);
        ExpectLoaded<double>("-2.5e3", -2500.0);
        ExpectLoaded<double>("7", 7.0);
        ExpectLoaded<String>("\"text\"", String("text"));
        ExpectLoaded<RegMode>("\"On\"", RegMode::On);
    }

    TEST(JsonDeserializerTest, ABoolIsOnlyAJsonBool) {
        ExpectRefused<bool>("1", true, "wants a boolean; got the number 1");
        ExpectRefused<bool>("0", true, "wants a boolean; got the number 0");
        ExpectRefused<bool>("\"true\"", false, "wants a boolean; got the string 'true'");
        ExpectRefused<bool>("null", true, "wants a boolean; got null");
        ExpectRefused<bool>("[]", true, "wants a boolean; got an array");
    }

    TEST(JsonDeserializerTest, AnIntegerIsOnlyAJsonIntegerInRange) {
        ExpectRefused<int32_t>("3.0", 5, "wants an integer; got the number 3.0");
        ExpectRefused<int32_t>("1.5", 5, "wants an integer; got the number 1.5");
        ExpectRefused<int32_t>("\"3\"", 5, "wants an integer; got the string '3'");
        ExpectRefused<int32_t>("true", 5, "wants an integer; got the boolean true");
        ExpectRefused<int32_t>("null", 5, "wants an integer; got null");
        ExpectRefused<int32_t>("{}", 5, "wants an integer; got an object");
        ExpectRefused<int32_t>("2147483648", 5, "wants an integer; got the number 2147483648 (out of range)");
        ExpectRefused<int32_t>("-2147483649", 5, "wants an integer; got the number -2147483649 (out of range)");
        ExpectRefused<int8_t>("200", 5, "wants an integer; got the number 200 (out of range)");
        ExpectRefused<uint8_t>("256", 5, "wants an integer; got the number 256 (out of range)");
        ExpectRefused<uint8_t>("-1", 5, "wants an integer; got the number -1 (out of range)");
        ExpectRefused<uint64_t>("-1", 5, "wants an integer; got the number -1 (out of range)");
        ExpectRefused<int64_t>("9223372036854775808", 5, "wants an integer; got the number 9223372036854775808 (out of range)");
        ExpectRefused<uint64_t>("18446744073709551616", 5, "wants an integer; got the number 18446744073709551616 (out of range)");
    }

    TEST(JsonDeserializerTest, AFloatIsAFiniteJsonNumber) {
        ExpectRefused<float>("\"1.5\"", 2.0f, "wants a number; got the string '1.5'");
        ExpectRefused<float>("true", 2.0f, "wants a number; got the boolean true");
        ExpectRefused<float>("null", 2.0f, "wants a number; got null");
        ExpectRefused<float>("1e39", 2.0f, "wants a number; got the number 1e39 (out of range)");
        ExpectRefused<double>("\"x\"", 2.0, "wants a number; got the string 'x'");
        ExpectRefused<double>("[1]", 2.0, "wants a number; got an array");
    }

    TEST(JsonDeserializerTest, ANumberBeyondTheDoubleRangeIsRefused) {
        // The text can say what a DOM cannot hold: a built document's infinity is written as null
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(R"({"k":1e400})"));
        double value = 2.0;

        EXPECT_FALSE(reader.ReadAttribute("k", value));

        EXPECT_EQ(ErrorsText(reader), "k: wants a number; got the number 1e400 (out of range)\n");
        EXPECT_EQ(value, 2.0);
    }

    TEST(JsonDeserializerTest, AStringIsOnlyAJsonString) {
        ExpectRefused<String>("5", String("old"), "wants a string; got the number 5");
        ExpectRefused<String>("null", String("old"), "wants a string; got null");
        ExpectRefused<String>("{}", String("old"), "wants a string; got an object");
        ExpectRefused<String>("false", String("old"), "wants a string; got the boolean false");
        ExpectRefused<RegMode>("1", RegMode::Auto, "wants a string; got the number 1");
        ExpectRefused<RegMode>("\"Bogus\"", RegMode::Auto, "Invalid enum value: 'Bogus'");
    }

    TEST(JsonDeserializerTest, APoolStringIsReadAsAString) {
        PoolString value;
        String errors;

        EXPECT_TRUE(LoadK("\"Hero\"", value, errors));
        EXPECT_EQ(value.ToStringView(), "Hero");
        EXPECT_FALSE(LoadK("12", value, errors));
        EXPECT_EQ(errors, "k: wants a string; got the number 12\n");
        EXPECT_EQ(value.ToStringView(), "Hero");
    }

    TEST(JsonDeserializerTest, ARefusedValueNamesTheValueCutAndWithoutControlCharacters) {
        const String longText(500, 'x');
        int32_t value = 0;
        String errors;

        EXPECT_FALSE(LoadK(Format("\"{}\"", longText), value, errors));
        EXPECT_TRUE(Contains(errors, Format("wants an integer; got the string '{}...'", String(32, 'x')))) << errors.c_str();
        EXPECT_LT(errors.size(), 100u);

        EXPECT_FALSE(LoadK("\"a\\nb\\tc\\u0001\"", value, errors));
        EXPECT_EQ(errors, "k: wants an integer; got the string 'a?b?c?'\n");

        // What the other readers quote: a C1 control is two bytes of UTF-8 and one mark
        EXPECT_EQ(IDeserializer::QuotableValue("a\xC2\x85z"), "a?z");
    }

    TEST(JsonDeserializerTest, NullWhereAValueIsExpectedIsRefused) {
        ProbeState state;
        const String document = R"({"flag":null,"i32":null,"text":null,"leaf":null,"leaves":null,"mode":null})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        state.Deserialize(reader);

        const String errors = ErrorsText(reader);
        EXPECT_TRUE(Contains(errors, "flag: wants a boolean; got null")) << errors.c_str();
        EXPECT_TRUE(Contains(errors, "i32: wants an integer; got null")) << errors.c_str();
        EXPECT_TRUE(Contains(errors, "text: wants a string; got null")) << errors.c_str();
        EXPECT_TRUE(Contains(errors, "leaf: wants an object; got null")) << errors.c_str();
        EXPECT_TRUE(Contains(errors, "leaves: wants an array; got null")) << errors.c_str();
        EXPECT_TRUE(Contains(errors, "mode: wants a string; got null")) << errors.c_str();
        EXPECT_EQ(Fuzz::DigestProbe(state), Fuzz::DigestProbe(ProbeState{}));
    }

    TEST(JsonDeserializerTest, AnObjectOrArrayOfTheWrongKindIsRefusedUnderItsName) {
        Optional<int32_t> maybe;
        Variant<int32_t, String> choice;
        String errors;

        EXPECT_FALSE(LoadK("[1]", choice, errors));
        EXPECT_EQ(errors, "k: wants an object; got an array\n");
        EXPECT_FALSE(LoadK("null", maybe, errors));
        EXPECT_EQ(errors, "k: wants an integer; got null\n");
        EXPECT_FALSE(maybe.has_value());

        Vector<int32_t> items{1};
        EXPECT_FALSE(LoadK("{}", items, errors));
        EXPECT_EQ(errors, "k: wants an array; got an object\n");
        EXPECT_EQ(items, (Vector<int32_t>{1}));
    }

    TEST(JsonDeserializerTest, ARefusedMathValueNamesItsMembers) {
        Quat rotation;
        Vec3 position;
        String errors;

        EXPECT_FALSE(LoadK("45", rotation, errors));
        EXPECT_EQ(errors, "k: wants a quaternion {x, y, z, w}, not degrees; got the number 45\n");
        EXPECT_FALSE(LoadK("[1,2,3]", position, errors));
        EXPECT_EQ(errors, "k: wants a vector {x, y, z}; got an array\n");
        // The form is that of one read: a member of the object is refused in its own words
        LoadK(R"({"x":"1","y":0,"z":0})", position, errors);
        EXPECT_EQ(errors, "k.x: wants a number; got the string '1'\n");
    }

    // -------------------------------------------------------------------------
    // Paths of errors
    // -------------------------------------------------------------------------

    TEST(JsonDeserializerTest, AnErrorNamesTheFieldPathWithElementPositions) {
        ProbeState state;
        const String document = R"({"leaves":[{"id":1},{"id":"x"},{"label":5}],"numbers":[1,"z"],"leaf":{"weight":true},"tree":{"children":[{"id":false}]}})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        state.Deserialize(reader);

        EXPECT_EQ(ErrorsText(reader), "leaf.weight: wants a number; got the boolean true\n"
                                      "leaves[1].id: wants an integer; got the string 'x'\n"
                                      "leaves[2].label: wants a string; got the number 5\n"
                                      "numbers[1].value: wants an integer; got the string 'z'\n"
                                      "tree.children[0].id: wants an integer; got the boolean false\n");
        EXPECT_EQ(state.leaves.size(), 3u);
        EXPECT_EQ(state.leaves[0].id, 1);
        EXPECT_EQ(state.numbers, (Vector<int32_t>{1, 0}));
    }

    // -------------------------------------------------------------------------
    // Containers
    // -------------------------------------------------------------------------

    TEST(JsonDeserializerTest, AVariantWithABadOrMissingIndexKeepsItsValue) {
        Variant<int32_t, String> choice = String("old");
        String errors;

        EXPECT_FALSE(LoadK(R"({"index":5,"value":1})", choice, errors));
        EXPECT_EQ(errors, "k.index: Invalid variant index 5\n");
        EXPECT_FALSE(LoadK(R"({"index":-1,"value":1})", choice, errors));
        EXPECT_EQ(errors, "k.index: Invalid variant index -1\n");
        EXPECT_FALSE(LoadK(R"({"value":1})", choice, errors));
        EXPECT_EQ(errors, "k.index: Variant index is missing\n");
        EXPECT_FALSE(LoadK(R"({"index":"1","value":"s"})", choice, errors));
        EXPECT_EQ(errors, "k.index: wants an integer; got the string '1'\n");
        EXPECT_EQ(std::get<String>(choice), "old");

        EXPECT_TRUE(LoadK(R"({"index":0,"value":4})", choice, errors));
        EXPECT_EQ(std::get<int32_t>(choice), 4);
        EXPECT_TRUE(LoadK(R"({"index":1,"value":"s"})", choice, errors));
        EXPECT_EQ(std::get<String>(choice), "s");
        EXPECT_TRUE(errors.empty());
    }

    TEST(JsonDeserializerTest, AMapReadsItsEntriesAndAKeyOfAnotherKindIsAnError) {
        HashMap<String, int32_t> table;
        Map<int32_t, String> ordered;
        String errors;

        EXPECT_TRUE(LoadK(R"([{"key":"a","value":1},{"key":"a","value":2},{"key":"b","value":3}])", table, errors));
        EXPECT_TRUE(errors.empty()) << errors.c_str();
        EXPECT_EQ(table.size(), 2u);
        EXPECT_EQ(table["a"], 1);
        EXPECT_EQ(table["b"], 3);

        EXPECT_TRUE(LoadK(R"([{"key":2,"value":"x"},{"key":"one","value":"y"}])", ordered, errors));
        EXPECT_EQ(errors, "k[1].key: wants an integer; got the string 'one'\n");
        EXPECT_EQ(ordered[2], "x");
        EXPECT_EQ(ordered[0], "y");
    }

    TEST(JsonDeserializerTest, AFixedContainerReportsWhatItCouldNotKeep) {
        FixedVector<int32_t, 2> items;
        String errors;

        EXPECT_TRUE(LoadK("[1,2,3]", items, errors));
        EXPECT_EQ(items.size(), 2u);
        EXPECT_EQ(errors, "k: Data lost, the fixed container is full: kept 2 of 3 items\n");
    }

    TEST(JsonDeserializerTest, AnUnknownOrDisabledFactoryElementIsReportedOrDropped) {
        NoHookProbeList list;
        const String document = R"({"items":[{"type":"Nope"},{"type":"NoHookProbeImpl","enabled":false,"value":1},{"type":"NoHookProbeImpl","value":2}]})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        reader.SetDiagnostics(DiagnosticsMode::Warn);

        list.Deserialize(reader);
        reader.FinishLoad();

        EXPECT_EQ(ErrorsText(reader), "items[0].type: Unknown factory type: 'Nope'\n");
        EXPECT_TRUE(reader.GetWarnings().empty()) << WarningsText(reader).c_str();
        ASSERT_EQ(list.items.size(), 1u);
        EXPECT_EQ(list.items[0]->GetValue(), 2);
    }

    // -------------------------------------------------------------------------
    // Unknown keys
    // -------------------------------------------------------------------------

    TEST(JsonDeserializerTest, AnUnknownKeyIsAFindingWithAHintForANearName) {
        ProbeState state;
        const String document = R"({"flg":true,"i32":3,"bogus":1,"leaf":{"idd":1,"id":2},"leaves":[{"id":1,"extra":2}],"numbers":[1]})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        reader.SetDiagnostics(DiagnosticsMode::Warn);

        state.Deserialize(reader);
        reader.FinishLoad();

        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
        const String warnings = WarningsText(reader);
        EXPECT_TRUE(Contains(warnings, "flg: Unknown key 'flg', did you mean 'flag'?\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "bogus: Unknown key 'bogus'\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "leaf.idd: Unknown key 'idd', did you mean 'id'?\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "leaves[0].extra: Unknown key 'extra'\n")) << warnings.c_str();
        EXPECT_EQ(reader.GetWarnings().size(), 4u) << warnings.c_str();
        EXPECT_EQ(state.i32, 3);
    }

    TEST(JsonDeserializerTest, AClosedScopeTakesNoNameOfItsParentAndAReopenedOneStartsEmpty) {
        const String document = R"({"alpha":1,"alpa":2,"first":{"inner":1,"inne":2},"beta":3,"bta":4,"second":{"other":1,"othr":2},"first2":{"inner":1,"innr":2}})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        reader.SetDiagnostics(DiagnosticsMode::Warn);

        int32_t value = 0;
        EXPECT_TRUE(reader.ReadAttribute("alpha", value));
        ASSERT_TRUE(reader.BeginObject("first"));
        EXPECT_TRUE(reader.ReadAttribute("inner", value));
        reader.EndObject();
        // The parent keeps asking after a child came and went; its older names must still be there
        EXPECT_TRUE(reader.ReadAttribute("beta", value));
        ASSERT_TRUE(reader.BeginObject("second"));
        EXPECT_TRUE(reader.ReadAttribute("other", value));
        reader.EndObject();
        ASSERT_TRUE(reader.BeginObject("first2"));
        EXPECT_TRUE(reader.ReadAttribute("inner", value));
        reader.EndObject();
        reader.FinishLoad();

        const String warnings = WarningsText(reader);
        EXPECT_TRUE(Contains(warnings, "alpa: Unknown key 'alpa', did you mean 'alpha'?\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "bta: Unknown key 'bta', did you mean 'beta'?\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "first.inne: Unknown key 'inne', did you mean 'inner'?\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "second.othr: Unknown key 'othr', did you mean 'other'?\n")) << warnings.c_str();
        EXPECT_TRUE(Contains(warnings, "first2.innr: Unknown key 'innr', did you mean 'inner'?\n")) << warnings.c_str();
        EXPECT_EQ(reader.GetWarnings().size(), 5u) << warnings.c_str();
    }

    TEST(JsonDeserializerTest, UnknownKeysAreErrorsUnderErrorAndNothingUnderOff) {
        const String document = R"({"flg":true})";

        ProbeState underError;
        JsonDeserializer strict;
        ASSERT_TRUE(strict.Load(document));
        strict.SetDiagnostics(DiagnosticsMode::Error);
        underError.Deserialize(strict);
        strict.FinishLoad();
        EXPECT_EQ(ErrorsText(strict), "flg: Unknown key 'flg', did you mean 'flag'?\n");

        ProbeState underOff;
        JsonDeserializer quiet;
        ASSERT_TRUE(quiet.Load(document));
        underOff.Deserialize(quiet);
        quiet.FinishLoad();
        EXPECT_FALSE(quiet.HasErrors());
        EXPECT_TRUE(quiet.GetWarnings().empty());
    }

    TEST(JsonDeserializerTest, AKeyTheCallerReadsByHandOrSkipsIsNotUnknown) {
        const String document = R"({"mine":1,"other":2})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        reader.SetDiagnostics(DiagnosticsMode::Warn);

        reader.NoteKnownKey("mine");
        reader.FinishLoad();
        EXPECT_EQ(WarningsText(reader), "other: Unknown key 'other'\n");

        const String other = R"({"a":{"x":1}})";
        JsonDeserializer skipping;
        ASSERT_TRUE(skipping.Load(other));
        skipping.SetDiagnostics(DiagnosticsMode::Warn);
        ASSERT_TRUE(skipping.BeginObject("a"));
        skipping.SkipScope();
        skipping.EndObject();
        skipping.FinishLoad();
        EXPECT_TRUE(skipping.GetWarnings().empty()) << WarningsText(skipping).c_str();
    }

    TEST(JsonDeserializerTest, ALongUnknownKeyIsCutAndCleanedInTheFinding) {
        const String document = Format("{{\"{}\\n\":1}}", String(300, 'k'));
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        reader.SetDiagnostics(DiagnosticsMode::Warn);

        reader.FinishLoad();

        ASSERT_EQ(reader.GetWarnings().size(), 1u);
        const StringView message = reader.GetWarnings()[0].errorMessage;
        EXPECT_LT(message.size(), 100u);
        EXPECT_EQ(message.find('\n'), StringView::npos);
    }

    // -------------------------------------------------------------------------
    // Limits and hostile documents
    // -------------------------------------------------------------------------

    TEST(JsonDeserializerTest, AnArrayOverTheLimitIsRefused) {
        String document = R"({"numbers":[)";
        for (size_t i = 0; i <= ReaderLimits::kMaxArrayElements; ++i) {
            document += i == 0 ? "1" : ",1";
        }
        document += "]}";
        ProbeState state;
        state.numbers = {9};
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        state.Deserialize(reader);

        EXPECT_EQ(ErrorsText(reader), "numbers: Array has more elements than the limit\n");
        EXPECT_EQ(state.numbers, (Vector<int32_t>{9}));
    }

    TEST(JsonDeserializerTest, TheListOfErrorsIsCapped) {
        String document = R"({"numbers":[)";
        for (size_t i = 0; i < ReaderLimits::kMaxRecordedErrors * 3; ++i) {
            document += i == 0 ? R"("x")" : R"(,"x")";
        }
        document += "]}";
        ProbeState state;
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        state.Deserialize(reader);

        ASSERT_EQ(reader.GetErrors().size(), ReaderLimits::kMaxRecordedErrors);
        EXPECT_TRUE(Contains(ErrorsText(reader), "Too many errors"));
    }

    TEST(JsonDeserializerTest, ADocumentThatIsNotAnObjectMakesEveryReadAnError) {
        for (const StringView text : {"[1]", "5", "null", "\"s\"", "true"}) {
            const String document(text.data(), text.size());
            JsonDeserializer reader;
            ASSERT_TRUE(reader.Load(document));
            int32_t number = 4;
            ProbeState state;

            EXPECT_FALSE(reader.ReadAttribute("i32", number)) << String(text).c_str();
            EXPECT_FALSE(reader.BeginObject("leaf"));
            size_t count = 0;
            EXPECT_FALSE(reader.BeginArray("leaves", "item", count));
            EXPECT_FALSE(reader.BeginArrayElement());
            state.Deserialize(reader);
            reader.FinishLoad();

            EXPECT_EQ(number, 4);
            EXPECT_TRUE(reader.HasErrors()) << String(text).c_str();
            EXPECT_TRUE(Contains(ErrorsText(reader), "i32: Document root is not an object")) << ErrorsText(reader).c_str();
        }
    }

    TEST(JsonDeserializerTest, CallsOutOfOrderAreIgnored) {
        const String document = R"({"list":[1]})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        reader.EndObject();
        reader.EndArray();
        reader.EndArrayElement();
        EXPECT_FALSE(reader.BeginArrayElement());
        size_t count = 0;
        ASSERT_TRUE(reader.BeginArray("list", "item", count));
        EXPECT_EQ(count, 1u);
        reader.EndObject();
        reader.EndArrayElement();
        ASSERT_TRUE(reader.BeginArrayElement());
        EXPECT_FALSE(reader.BeginArrayElement());
        int32_t value = 0;
        EXPECT_TRUE(reader.ReadAttribute("value", value));
        EXPECT_EQ(value, 1);
        EXPECT_FALSE(reader.ReadAttribute("other", value));
        reader.EndArrayElement();
        EXPECT_FALSE(reader.BeginArrayElement());
        reader.EndArray();
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
    }

    TEST(JsonDeserializerTest, AControlCharacterOfTheDocumentIsReplacedInAnErrorMessage) {
        const String document = R"({"mode":"Aus\u007f\u001b:[]}to"})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        DiagnosticsMode mode = DiagnosticsMode::Warn;
        EXPECT_FALSE(Ser::Load(reader, mode, "mode"));
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_EQ(reader.GetErrors()[0].errorMessage, "Invalid enum value: 'Aus??:[]}to'");
    }

    TEST(JsonDeserializerTest, APoolStringOverTheCapIsRefusedAndAStringIsNot) {
        const String overCap(ReaderLimits::kMaxPoolStringBytes + 1, 'j');
        const String document = Format("{{\"k\":\"{}\"}}", overCap);
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));

        const size_t before = PoolString::GetStats().stringCount;
        PoolString pooled;
        EXPECT_FALSE(reader.ReadAttribute("k", pooled));
        EXPECT_EQ(PoolString::GetStats().stringCount, before);
        EXPECT_TRUE(pooled.ToStringView().empty());
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_NE(reader.GetErrors()[0].errorMessage.find("kMaxPoolStringBytes"), String::npos);

        String plain;
        EXPECT_TRUE(reader.ReadAttribute("k", plain));
        EXPECT_EQ(plain, overCap);
    }

    TEST(JsonDeserializerTest, ALookupNeverInterns) {
        constexpr StringView kNeverInterned = "json_deserializer_never_interned_lookup";
        const String document = R"({"a":1})";
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        int32_t value = 0;

        EXPECT_FALSE(reader.ReadAttribute(kNeverInterned, value));
        EXPECT_FALSE(reader.HasKey(kNeverInterned));
        EXPECT_FALSE(reader.BeginObject(kNeverInterned));

        EXPECT_FALSE(PoolString::Find(kNeverInterned).has_value());
    }

    // =============================================================================
    // Names of the input (PoolNameMode)
    // =============================================================================

    namespace {

        bool IsPooled(const String& text) {
            return PoolString::Find(StringView(text)).has_value();
        }

        /// True when an error stands under @p path and quotes @p name
        bool HasNameError(const IDeserializer& reader, StringView path, const String& name) {
            for (const DeserializeError& error : reader.GetErrors()) {
                if (error.path == path && error.errorMessage.find(name) != String::npos) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TEST(JsonDeserializerTest, KnownNamesOnlyRefusesANewNameAndKeepsTheTarget) {
        const String fresh = FreshText("json_new");
        const String known = FreshText("json_known");
        const PoolString pooled = PoolString::Intern(StringView(known));
        const String refused = Format("{{\"k\":\"{}\"}}", fresh);
        const String accepted = Format("{{\"k\":\"{}\"}}", known);
        JsonDeserializer reader;
        reader.SetPoolNameMode(PoolNameMode::KnownOnly);

        PoolString value = "json_target"_intern;
        ASSERT_TRUE(reader.Load(refused));
        EXPECT_FALSE(Ser::Load(reader, value, "k"));
        EXPECT_EQ(value, "json_target"_intern);
        EXPECT_TRUE(reader.HasRefusedName());
        EXPECT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_TRUE(HasNameError(reader, "k", fresh)) << ErrorsText(reader).c_str();
        EXPECT_FALSE(IsPooled(fresh));

        // The next document of the same reader: the mode stays, the refusal does not
        ASSERT_TRUE(reader.Load(accepted));
        EXPECT_FALSE(reader.HasRefusedName());
        EXPECT_TRUE(Ser::Load(reader, value, "k"));
        EXPECT_EQ(value, pooled);
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();

        // An error of another kind is no refused name
        ASSERT_TRUE(reader.Load(R"({"k":7})"));
        EXPECT_FALSE(Ser::Load(reader, value, "k"));
        EXPECT_FALSE(reader.HasRefusedName());
    }

    TEST(JsonDeserializerTest, SkippingUnknownNamesReportsNothingAndInternsNothing) {
        const String fresh = FreshText("json_skipped");
        const String known = FreshText("json_kept");
        const PoolString pooled = PoolString::Intern(StringView(known));
        const String document = Format(R"({{"fresh":"{}","known":"{}","long":"{}"}})", fresh, known, String(ReaderLimits::kMaxPoolStringBytes + 1, 'j'));
        JsonDeserializer reader;
        reader.SetPoolNameMode(PoolNameMode::SkipUnknown);
        ASSERT_TRUE(reader.Load(document));

        PoolString skipped = "json_target"_intern;
        PoolString kept;
        EXPECT_TRUE(Ser::Load(reader, skipped, "fresh"));
        EXPECT_TRUE(Ser::Load(reader, kept, "known"));
        EXPECT_TRUE(skipped.Empty());
        EXPECT_EQ(kept, pooled);
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
        EXPECT_FALSE(IsPooled(fresh));

        // What the load under Intern would refuse is still reported
        EXPECT_FALSE(Ser::Load(reader, kept, "long"));
        EXPECT_TRUE(reader.HasErrors());
        EXPECT_FALSE(reader.HasRefusedName());
    }

    TEST(JsonDeserializerTest, TheNewKeysOfAMapFollowThePoolNameMode) {
        const String first = FreshText("json_map_first");
        const String second = FreshText("json_map_second");
        const String document = Format(R"({{"k":[{{"key":"{}","value":1}},{{"key":"{}","value":2}}]}})", first, second);
        JsonDeserializer reader;
        HashMap<PoolString, int32_t> map;

        reader.SetPoolNameMode(PoolNameMode::KnownOnly);
        ASSERT_TRUE(reader.Load(document));
        Ser::Load(reader, map, "k");
        EXPECT_EQ(reader.GetErrors().size(), 2u) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "k[0].key", first)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "k[1].key", second)) << ErrorsText(reader).c_str();

        reader.SetPoolNameMode(PoolNameMode::SkipUnknown);
        ASSERT_TRUE(reader.Load(document));
        EXPECT_TRUE(Ser::Load(reader, map, "k"));
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
        EXPECT_FALSE(IsPooled(first));
        EXPECT_FALSE(IsPooled(second));

        reader.SetPoolNameMode(PoolNameMode::Intern);
        ASSERT_TRUE(reader.Load(document));
        EXPECT_TRUE(Ser::Load(reader, map, "k"));
        EXPECT_EQ(map.size(), 2u);
        EXPECT_TRUE(IsPooled(first));
        EXPECT_TRUE(IsPooled(second));
    }

    TEST(JsonDeserializerTest, ACanvasWithNewNamesLoadsWithoutGrowingThePool) {
        // The names of an element and of a UI component, and the theme tokens inside a colour, a box shadow, a text outline and a text shadow
        const String element = FreshText("json_element");
        const String family = FreshText("json_family");
        const String fill = FreshText("jsonFill");
        const String shadow = FreshText("jsonShadow");
        const String textColor = FreshText("jsonText");
        const String outline = FreshText("jsonOutline");
        const String drop = FreshText("jsonDrop");
        const String document = Format(R"({{"elements":[{{"type":"UIElement","name":"{}","color":"@{}","shadow":"0,2,4,0,@{}","components":[)"
                                       R"({{"type":"UITextComponent","fontFamily":"{}","textColor":"@{}","textOutline":"2,@{}","textShadow":"1,1,@{}"}}]}}]}})",
                                       element, fill, shadow, family, textColor, outline, drop);
        const auto expectNonePooled = [&] {
            for (const String* name : {&element, &family, &fill, &shadow, &textColor, &outline, &drop}) {
                EXPECT_FALSE(IsPooled(*name)) << name->c_str();
            }
        };
        JsonDeserializer reader;

        reader.SetPoolNameMode(PoolNameMode::KnownOnly);
        ASSERT_TRUE(reader.Load(document));
        New<UICanvasComponent>()->Deserialize(reader);
        // One error each: a refused token is not also an invalid value
        EXPECT_EQ(reader.GetErrors().size(), 7u) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].name", element)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].color", fill)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].shadow", shadow)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].components[0].fontFamily", family)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].components[0].textColor", textColor)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].components[0].textOutline", outline)) << ErrorsText(reader).c_str();
        EXPECT_TRUE(HasNameError(reader, "elements[0].components[0].textShadow", drop)) << ErrorsText(reader).c_str();
        expectNonePooled();

        reader.SetPoolNameMode(PoolNameMode::SkipUnknown);
        ASSERT_TRUE(reader.Load(document));
        New<UICanvasComponent>()->Deserialize(reader);
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
        expectNonePooled();

        reader.SetPoolNameMode(PoolNameMode::Intern);
        ASSERT_TRUE(reader.Load(document));
        New<UICanvasComponent>()->Deserialize(reader);
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
        for (const String* name : {&element, &family, &fill, &shadow, &textColor, &outline, &drop}) {
            EXPECT_TRUE(IsPooled(*name)) << name->c_str();
        }

        // Once the pool holds them, a load that takes only known names reads the same document
        reader.SetPoolNameMode(PoolNameMode::KnownOnly);
        ASSERT_TRUE(reader.Load(document));
        New<UICanvasComponent>()->Deserialize(reader);
        EXPECT_FALSE(reader.HasErrors()) << ErrorsText(reader).c_str();
    }

}  // namespace BECore::Tests
