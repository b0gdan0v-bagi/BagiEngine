#include "ScriptFieldsTest.h"

#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ScriptFieldsTest.gen.hpp>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using ScriptFieldsTestData::ScriptFieldHolder;

    namespace {

        ScriptFieldDecl Declare(StringView name, ScriptFieldValue value) {
            ScriptFieldDecl field;
            field.name.assign(name.data(), name.size());
            // The alternatives are in the order of the types
            field.type = static_cast<ScriptFieldType>(value.index());
            field.defaultValue = std::move(value);
            return field;
        }

        /// One field of every type; `speed` has bounds
        IntrusivePtr<ScriptFieldSchema> PatrolSchema() {
            Vector<ScriptFieldDecl> fields;
            fields.push_back(Declare("speed", 80.0));
            fields.back().min = 0.0;
            fields.back().max = 500.0;
            fields.push_back(Declare("greeting", String("halt")));
            fields.push_back(Declare("loop", true));
            fields.push_back(Declare("offset", Vec3{0.0f, 16.0f, 0.0f}));
            fields.push_back(Declare("tint", Color{255, 136, 0, 255}));
            auto schema = New<ScriptFieldSchema>();
            schema->Assign(std::move(fields));
            return schema;
        }

        ScriptFieldEntry Entry(StringView name, StringView type, StringView value) {
            ScriptFieldEntry entry;
            entry.name.assign(name.data(), name.size());
            entry.type.assign(type.data(), type.size());
            entry.value.assign(value.data(), value.size());
            return entry;
        }

        /// "name:type:value" of every stored entry, one per line
        String Stored(const ScriptFieldHolder& holder) {
            String text;
            for (const ScriptFieldEntry& entry : holder.values.GetEntries()) {
                text += Format("{}:{}:{}\n", entry.name, entry.type, entry.value);
            }
            return text;
        }

        TypedRef Ref(ScriptFieldHolder& holder) {
            return TypedRef::Of(holder);
        }

        template <typename T>
        T Read(ScriptFieldHolder& holder, StringView path) {
            const auto read = GetProperty(Ref(holder), path);
            EXPECT_TRUE(read.has_value()) << String(path).c_str() << ": " << (read.has_value() ? "" : read.error().message.c_str());
            if (!read.has_value()) {
                return T{};
            }
            const T* value = std::get_if<T>(&*read);
            EXPECT_NE(value, nullptr) << String(path).c_str();
            return value != nullptr ? *value : T{};
        }

        /// The code of a refused write, or nothing when it went through
        Optional<PropertyErrorCode> Write(ScriptFieldHolder& holder, StringView path, const PropertyValue& value) {
            const auto written = SetProperty(Ref(holder), path, value);
            return written.has_value() ? std::nullopt : Optional<PropertyErrorCode>(written.error().code);
        }

        PropertyValue Text(StringView text) {
            return PropertyValue(std::in_place_type<String>, text.data(), text.size());
        }

        /// Entries of every kind a file can hold: fitting, without a type, undeclared, of another type and with a bad text
        Vector<ScriptFieldEntry> MixedEntries() {
            Vector<ScriptFieldEntry> entries;
            entries.push_back(Entry("speed", "number", "120"));
            entries.push_back(Entry("greeting", "", "who \"goes\" <there>"));
            entries.push_back(Entry("gone", "number", "7"));
            entries.push_back(Entry("loop", "string", "yes"));
            entries.push_back(Entry("offset", "vector", "1,2"));
            return entries;
        }

        constexpr StringView kMixedStored = "speed:number:120\ngreeting::who \"goes\" <there>\ngone:number:7\nloop:string:yes\noffset:vector:1,2\n";

        ScriptFieldHolder MixedHolder() {
            ScriptFieldHolder holder;
            holder.values.SetEntries(MixedEntries());
            holder.after = 5;
            return holder;
        }

        /// A target with a schema and a stale entry, so that a load that does nothing or drops the schema shows
        ScriptFieldHolder StaleHolder() {
            ScriptFieldHolder holder;
            holder.values.SetSchema(PatrolSchema());
            holder.values.SetEntries({Entry("speed", "number", "1")});
            return holder;
        }

        void ExpectMixed(ScriptFieldHolder& loaded) {
            EXPECT_EQ(Stored(loaded), kMixedStored);
            EXPECT_EQ(loaded.after, 5);
            EXPECT_EQ(Read<double>(loaded, "values.speed"), 120.0);
        }

        /// A node, a node list and a choice
        IntrusivePtr<ScriptFieldSchema> LinkSchema() {
            Vector<ScriptFieldDecl> fields;
            fields.push_back(Declare("door", String()));
            fields.back().type = ScriptFieldType::Node;
            fields.push_back(Declare("spots", Vector<String>()));
            fields.back().type = ScriptFieldType::Nodes;
            fields.push_back(Declare("mode", String("walk")));
            fields.back().type = ScriptFieldType::Choice;
            fields.back().options = {"walk", "fly"};
            auto schema = New<ScriptFieldSchema>();
            schema->Assign(std::move(fields));
            return schema;
        }

        ScriptFieldEntry ListEntry(StringView name, Vector<String> items) {
            ScriptFieldEntry entry = Entry(name, "nodes", "");
            entry.items = std::move(items);
            return entry;
        }

        /// The stored list of the only entry
        Vector<String> Items(const ScriptFieldHolder& holder) {
            return holder.values.GetEntries().size() == 1 ? holder.values.GetEntries().front().items : Vector<String>{"not one entry"};
        }

        /// A write of a client that may put a new text into the pool, as a reference write does
        Optional<PropertyErrorCode> WriteReference(ScriptFieldHolder& holder, StringView path, StringView text) {
            const auto written = SetProperty(Ref(holder), path, Text(text), SetOptions{.allowInterning = true});
            return written.has_value() ? std::nullopt : Optional<PropertyErrorCode>(written.error().code);
        }

    }  // namespace

    TEST(ScriptFieldsTest, EveryEntryComesBackThroughXmlJsonAndBinary) {
        const ScriptFieldHolder holder = MixedHolder();

        XmlSerializer xml;
        if (xml.BeginObject("Holder")) {
            holder.Serialize(xml);
            xml.EndObject();
        }
        XmlDeserializer xmlReader;
        xmlReader.SetDiagnostics(DiagnosticsMode::Error);
        ASSERT_TRUE(xmlReader.LoadFromString(xml.SaveToString()));
        ScriptFieldHolder fromXml = StaleHolder();
        ASSERT_TRUE(xmlReader.BeginObject("Holder"));
        fromXml.Deserialize(xmlReader);
        xmlReader.EndObject();
        EXPECT_FALSE(xmlReader.HasErrors());
        ExpectMixed(fromXml);

        String json;
        JsonWriter writer{json};
        JsonStreamSerializer jsonSerializer{writer};
        jsonSerializer.BeginObject("Holder");
        holder.Serialize(jsonSerializer);
        jsonSerializer.EndObject();
        jsonSerializer.Finish();
        // A list of objects, which is what a client sends back
        EXPECT_NE(json.find("\"values\":[{\"name\":\"speed\",\"type\":\"number\",\"value\":\"120\"}"), String::npos) << json.c_str();
        JsonDeserializer jsonReader;
        ASSERT_TRUE(jsonReader.Load(json));
        ScriptFieldHolder fromJson = StaleHolder();
        ASSERT_TRUE(jsonReader.BeginObject("Holder"));
        fromJson.Deserialize(jsonReader);
        jsonReader.EndObject();
        EXPECT_FALSE(jsonReader.HasErrors());
        ExpectMixed(fromJson);

        BinarySerializer binary;
        if (binary.BeginObject("Holder")) {
            holder.Serialize(binary);
            binary.EndObject();
        }
        BinaryDeserializer binaryReader;
        ASSERT_TRUE(binaryReader.LoadFromBuffer(binary.GetData()));
        ScriptFieldHolder fromBinary = StaleHolder();
        ASSERT_TRUE(binaryReader.BeginObject("Holder"));
        fromBinary.Deserialize(binaryReader);
        binaryReader.EndObject();
        EXPECT_FALSE(binaryReader.HasErrors());
        ExpectMixed(fromBinary);
    }

    TEST(ScriptFieldsTest, AReadGivesTheDefaultAndStoresNothing) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());

        EXPECT_EQ(Read<double>(holder, "values.speed"), 80.0);
        EXPECT_EQ(Read<String>(holder, "values.greeting"), "halt");
        EXPECT_EQ(Read<bool>(holder, "values.loop"), true);
        EXPECT_EQ(Read<double>(holder, "values.offset.y"), 16.0);
        EXPECT_EQ(Read<uint64_t>(holder, "values.tint.g"), 136u);
        EXPECT_TRUE(holder.values.GetEntries().empty());
    }

    TEST(ScriptFieldsTest, AWriteByPathStoresTheWholeValueOfItsField) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());

        EXPECT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, 12.5)), std::nullopt);
        EXPECT_EQ(Write(holder, "values.greeting", Text("stop")), std::nullopt);
        EXPECT_EQ(Write(holder, "values.loop", PropertyValue(std::in_place_type<bool>, false)), std::nullopt);
        EXPECT_EQ(Write(holder, "values.offset.x", PropertyValue(std::in_place_type<double>, -1.5)), std::nullopt);
        EXPECT_EQ(Write(holder, "values.tint.a", PropertyValue(std::in_place_type<int64_t>, 128)), std::nullopt);
        EXPECT_EQ(Stored(holder), "speed:number:12.5\ngreeting:string:stop\nloop:boolean:false\noffset:vector:-1.5,16,0\ntint:color:#FF880080\n");

        // A second write changes the entry it made
        EXPECT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<int64_t>, 500)), std::nullopt);
        EXPECT_EQ(holder.values.GetEntries().size(), 5u);
        EXPECT_EQ(Read<double>(holder, "values.speed"), 500.0);
    }

    TEST(ScriptFieldsTest, ARefusedWriteStoresNothing) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());

        EXPECT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, 501.0)), PropertyErrorCode::out_of_range);
        EXPECT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, -1.0)), PropertyErrorCode::out_of_range);
        EXPECT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, std::numeric_limits<double>::infinity())), PropertyErrorCode::out_of_range);
        EXPECT_EQ(Write(holder, "values.loop", Text("yes")), PropertyErrorCode::type_mismatch);
        EXPECT_EQ(Write(holder, "values.jump", PropertyValue(std::in_place_type<double>, 1.0)), PropertyErrorCode::not_found);
        EXPECT_TRUE(holder.values.GetEntries().empty());
    }

    TEST(ScriptFieldsTest, AScriptReadsAndWritesAColourWhole) {
        ControlRoots roots;
        ScriptHost host{roots};
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());
        const ScriptHandle handle = Require(host.Attach(Ref(holder)));

        const auto refused = host.Set(handle, "values.tint", ScriptValue(StringView("reddish")));
        ASSERT_FALSE(refused.has_value());
        EXPECT_TRUE(holder.values.GetEntries().empty()) << Stored(holder).c_str();

        const auto written = host.Set(handle, "values.tint", ScriptValue(StringView("#10203040")));
        ASSERT_TRUE(written.has_value()) << written.error().message.c_str();
        EXPECT_EQ(Stored(holder), "tint:color:#10203040\n");

        const auto read = host.Get(handle, "values.tint");
        ASSERT_TRUE(read.has_value()) << read.error().message.c_str();
        const ScriptColor* color = std::get_if<ScriptColor>(&*read);
        ASSERT_NE(color, nullptr);
        EXPECT_EQ(color->color.g, 32);
        host.Detach(handle);
    }

    TEST(ScriptFieldsTest, AnEntryThatDoesNotFitIsKeptAndListedWhileTheDefaultRuns) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());
        Vector<ScriptFieldEntry> entries;
        entries.push_back(Entry("speed", "string", "fast"));
        entries.push_back(Entry("loop", "boolean", "maybe"));
        entries.push_back(Entry("offset", "vector", "1,2,3,4"));
        entries.push_back(Entry("tint", "color", "@primary"));
        entries.push_back(Entry("gone", "number", "7"));
        entries.push_back(Entry("greeting", "text", "hi"));
        holder.values.SetEntries(std::move(entries));

        EXPECT_EQ(Read<double>(holder, "values.speed"), 80.0);
        EXPECT_EQ(Read<bool>(holder, "values.loop"), true);
        EXPECT_EQ(Read<double>(holder, "values.offset.y"), 16.0);
        EXPECT_EQ(Read<String>(holder, "values.greeting"), "halt");
        EXPECT_EQ(Read<String>(holder, "values.unused[4].name"), "gone");
        EXPECT_EQ(Read<String>(holder, "values.unused[0].value"), "fast");
        EXPECT_EQ(Write(holder, "values.unused[0].value", Text("80")), PropertyErrorCode::read_only);

        // The new value of a retyped field stands beside the old one
        EXPECT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, 90.0)), std::nullopt);
        EXPECT_EQ(holder.values.GetEntries().size(), 7u);
        EXPECT_EQ(Read<double>(holder, "values.speed"), 90.0);
        EXPECT_EQ(Read<String>(holder, "values.unused[0].value"), "fast");
    }

    TEST(ScriptFieldsTest, AStoredNumberPastTheBoundsAndASecondEntryOfAFieldAreUnused) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());
        holder.values.SetEntries({Entry("speed", "", "900"), Entry("greeting", "", "one"), Entry("greeting", "", "two")});

        EXPECT_EQ(Read<double>(holder, "values.speed"), 80.0);
        EXPECT_EQ(Read<String>(holder, "values.greeting"), "one");
        EXPECT_EQ(Read<String>(holder, "values.unused[0].value"), "900");
        EXPECT_EQ(Read<String>(holder, "values.unused[1].value"), "two");
    }

    TEST(ScriptFieldsTest, AnEntryThatFitsAgainDoesNotBeatTheNewerValue) {
        const auto withMax = [](double max) {
            ScriptFieldDecl speed = Declare("speed", 80.0);
            speed.max = max;
            auto schema = New<ScriptFieldSchema>();
            schema->Assign({speed});
            return schema;
        };
        ScriptFieldHolder holder;
        holder.values.SetSchema(withMax(200.0));
        ASSERT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, 150.0)), std::nullopt);

        holder.values.SetSchema(withMax(100.0));
        ASSERT_EQ(Write(holder, "values.speed", PropertyValue(std::in_place_type<double>, 50.0)), std::nullopt);

        holder.values.SetSchema(withMax(200.0));
        EXPECT_EQ(Read<double>(holder, "values.speed"), 50.0);
        EXPECT_EQ(Read<String>(holder, "values.unused[0].value"), "150");
    }

    TEST(ScriptFieldsTest, OnlyARemovalChangesTheUnusedList) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(PatrolSchema());
        holder.values.SetEntries(MixedEntries());

        const auto inserted = InsertListElement(Ref(holder), "values.unused", std::nullopt, {});
        ASSERT_FALSE(inserted.has_value());

        // Position 1 of the unused entries, which is another position among all of them
        const auto removed = RemoveListElement(Ref(holder), "values.unused", 1);
        ASSERT_TRUE(removed.has_value()) << removed.error().message.c_str();
        EXPECT_EQ(Stored(holder), "speed:number:120\ngreeting::who \"goes\" <there>\ngone:number:7\noffset:vector:1,2\n");

        ASSERT_TRUE(RemoveListElement(Ref(holder), "values.unused", 0).has_value());
        ASSERT_TRUE(RemoveListElement(Ref(holder), "values.unused", 0).has_value());
        // With nothing unused the list is no member
        const auto gone = GetProperty(Ref(holder), "values.unused[0].name");
        ASSERT_FALSE(gone.has_value());
        EXPECT_EQ(gone.error().code, PropertyErrorCode::not_found);
    }

    TEST(ScriptFieldsTest, TheHistoryTakesTheFieldBackAndToEmpty) {
        ScriptFieldHolder holder;
        const TypeInfo& type = *Ref(holder).type;
        const Vector<FieldRef> fields = TypeRegistry::GetInstance().AllFields(type);
        const FieldRef& values = At(fields, 0);

        const String empty = SaveReflectedField(Ref(holder), values);
        holder.values.SetEntries(MixedEntries());
        const String filled = SaveReflectedField(Ref(holder), values);

        ASSERT_TRUE(LoadReflectedField(Ref(holder), *values.field, empty));
        EXPECT_TRUE(holder.values.GetEntries().empty());
        ASSERT_TRUE(LoadReflectedField(Ref(holder), *values.field, filled));
        EXPECT_EQ(Stored(holder), kMixedStored);
    }

    TEST(ScriptFieldsTest, ALinkAListAndAChoiceComeBackThroughXmlAndBinary) {
        ScriptFieldHolder holder;
        holder.values.SetEntries({Entry("door", "node", "1a2b/3c4d"), ListEntry("spots", {"aa", "", "bb"}), Entry("mode", "choice", "fly")});
        holder.after = 5;
        const auto expectBack = [](ScriptFieldHolder& loaded) {
            EXPECT_EQ(Stored(loaded), "door:node:1a2b/3c4d\nspots:nodes:\nmode:choice:fly\n");
            ASSERT_EQ(loaded.values.GetEntries().size(), 3u);
            EXPECT_EQ(loaded.values.GetEntries()[1].items, (Vector<String>{"aa", "", "bb"}));
            EXPECT_TRUE(loaded.values.GetEntries()[0].items.empty());
            EXPECT_EQ(loaded.after, 5);
            EXPECT_EQ(Read<String>(loaded, "values.spots[2]"), "bb");
        };

        XmlSerializer xml;
        if (xml.BeginObject("Holder")) {
            holder.Serialize(xml);
            xml.EndObject();
        }
        XmlDeserializer xmlReader;
        ASSERT_TRUE(xmlReader.LoadFromString(xml.SaveToString()));
        ScriptFieldHolder fromXml;
        fromXml.values.SetSchema(LinkSchema());
        ASSERT_TRUE(xmlReader.BeginObject("Holder"));
        fromXml.Deserialize(xmlReader);
        xmlReader.EndObject();
        EXPECT_FALSE(xmlReader.HasErrors());
        expectBack(fromXml);

        BinarySerializer binary;
        if (binary.BeginObject("Holder")) {
            holder.Serialize(binary);
            binary.EndObject();
        }
        BinaryDeserializer binaryReader;
        ASSERT_TRUE(binaryReader.LoadFromBuffer(binary.GetData()));
        ScriptFieldHolder fromBinary;
        fromBinary.values.SetSchema(LinkSchema());
        ASSERT_TRUE(binaryReader.BeginObject("Holder"));
        fromBinary.Deserialize(binaryReader);
        binaryReader.EndObject();
        EXPECT_FALSE(binaryReader.HasErrors());
        expectBack(fromBinary);
    }

    TEST(ScriptFieldsTest, ALinkAndAChoiceAreReadAndWrittenByPath) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(LinkSchema());
        EXPECT_EQ(Read<String>(holder, "values.door"), "");
        EXPECT_EQ(Read<String>(holder, "values.mode"), "walk");
        EXPECT_TRUE(holder.values.GetEntries().empty());

        EXPECT_EQ(WriteReference(holder, "values.door", "1a2b"), std::nullopt);
        EXPECT_EQ(Write(holder, "values.mode", Text("fly")), std::nullopt);
        EXPECT_EQ(Stored(holder), "door:node:1a2b\nmode:choice:fly\n");
        EXPECT_EQ(Read<String>(holder, "values.door"), "1a2b");

        EXPECT_EQ(Write(holder, "values.mode", Text("swim")), PropertyErrorCode::out_of_range);
        EXPECT_EQ(Stored(holder), "door:node:1a2b\nmode:choice:fly\n");
        // A reference goes into the pool, so a writer that may not add to it may not write one
        EXPECT_EQ(Write(holder, "values.door", Text("no such id in the pool")), PropertyErrorCode::interning);

        EXPECT_EQ(WriteReference(holder, "values.door", ""), std::nullopt);
        EXPECT_EQ(Stored(holder), "door:node:\nmode:choice:fly\n");
    }

    TEST(ScriptFieldsTest, ANodeListTakesAndGivesElements) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(LinkSchema());

        const auto added = InsertListElement(Ref(holder), "values.spots");
        ASSERT_TRUE(added.has_value()) << added.error().message.c_str();
        EXPECT_EQ(Items(holder), (Vector<String>{""}));

        EXPECT_EQ(WriteReference(holder, "values.spots[0]", "aa"), std::nullopt);
        ASSERT_TRUE(InsertListElement(Ref(holder), "values.spots").has_value());
        EXPECT_EQ(WriteReference(holder, "values.spots[1]", "bb"), std::nullopt);
        ASSERT_TRUE(InsertListElement(Ref(holder), "values.spots", 1).has_value());
        EXPECT_EQ(Items(holder), (Vector<String>{"aa", "", "bb"}));

        const auto removed = RemoveListElement(Ref(holder), "values.spots", 0);
        ASSERT_TRUE(removed.has_value()) << removed.error().message.c_str();
        EXPECT_EQ(Items(holder), (Vector<String>{"", "bb"}));
    }

    TEST(ScriptFieldsTest, AnEntryOfAnotherLinkShapeOrOptionIsKeptAndUnused) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(LinkSchema());
        Vector<ScriptFieldEntry> entries;
        entries.push_back(ListEntry("door", {"aa"}));
        entries.push_back(Entry("spots", "node", "bb"));
        entries.push_back(Entry("spots", "", "cc"));
        entries.push_back(Entry("mode", "choice", "swim"));
        holder.values.SetEntries(std::move(entries));

        EXPECT_EQ(Read<String>(holder, "values.door"), "");
        EXPECT_EQ(Read<String>(holder, "values.mode"), "walk");
        EXPECT_EQ(Read<String>(holder, "values.unused[0].items[0]"), "aa");
        EXPECT_EQ(Read<String>(holder, "values.unused[2].value"), "cc");
        EXPECT_EQ(Read<String>(holder, "values.unused[3].value"), "swim");
    }

    TEST(ScriptFieldsTest, TheDeclaredListShowsWhatALinkAndAChoiceHoldAndTheOptions) {
        ScriptFieldHolder holder;
        holder.values.SetSchema(LinkSchema());
        holder.values.SetEntries({ListEntry("spots", {"aa", "bb"})});

        const auto declared = [&holder] {
            String json;
            JsonWriter writer{json};
            JsonStreamSerializer serializer{writer};
            serializer.BeginObject("Report");
            Ser::Save(serializer, ScriptFieldList{&holder.values}, "declared");
            serializer.EndObject();
            serializer.Finish();
            return json;
        };
        const String json = declared();

        EXPECT_NE(json.find(R"({"name":"door","type":"node","value":"","set":false})"), String::npos) << json.c_str();
        EXPECT_NE(json.find(R"({"name":"spots","type":"nodes","value":["aa","bb"],"set":true})"), String::npos) << json.c_str();
        EXPECT_NE(json.find(R"({"name":"mode","type":"choice","value":"walk","set":false,"options":["walk","fly"]})"), String::npos) << json.c_str();

        holder.values.SetEntries({});
        const String unset = declared();
        EXPECT_NE(unset.find(R"({"name":"spots","type":"nodes","value":[],"set":false})"), String::npos) << unset.c_str();
    }

    TEST(ScriptFieldsTest, ALoadKeepsNoMoreEntriesThanTheBoundAndSaysSo) {
        XmlSerializer xml;
        if (xml.BeginObject("Holder")) {
            const Vector<ScriptFieldEntry> entries(kMaxScriptFieldEntries + 1, Entry("speed", "number", "1"));
            Ser::Save(xml, entries, "values");
            xml.EndObject();
        }
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(xml.SaveToString()));
        ScriptFieldHolder holder;
        ASSERT_TRUE(reader.BeginObject("Holder"));
        holder.Deserialize(reader);
        reader.EndObject();

        EXPECT_EQ(holder.values.GetEntries().size(), kMaxScriptFieldEntries);
        EXPECT_TRUE(reader.HasErrors());
    }

}  // namespace BECore::Tests
