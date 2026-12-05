// A write that leaves out the fields equal to those of a default object, and its load into a default-made one (Reflection/Diff/ChangedFields.h).

#include "ReflectedChangedFieldsTest.h"

#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/Diff/ChangedFields.h>
#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Save/SaveGame.h>
#include <BECore/Save/SaveTestSupport.h>
#include <Common/Printers.h>
#include <EASTL/sort.h>
#include <Generated/ReflectedChangedFieldsTest.gen.hpp>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    using namespace ReflectedChangedFieldsData;

    namespace {

        constexpr SaveSchema kSchema{"ChangedFields", 1, 1};

        /// Every field differs from the default one, with the cases a load without its key would get wrong
        void Change(ChangedFieldsOwner& owner) {
            owner.level = 4;
            owner.weight = 2.5;
            owner.serial = 8;
            owner.inner.first = 11;
            owner.inner.maybe.reset();
            owner.bonus.reset();
            owner.motto = String("onward");
            owner.filled.clear();
            owner.flat.amount = 9;
            owner.title.clear();
            owner.tag = "relic"_intern;
            owner.open = false;
            owner.mode = ChangedFieldsMode::Wild;
            owner.ratio = 0.5f;
            owner.seats[1] = 9;
            owner.link.second = "two";
            owner.scores.emplace("wood"_intern, 12);
            owner.rooms[3].second = 30;
            owner.choice = ChangedFieldsInner{};
            owner.item = New<ChangedFieldsItem>();
            owner.item->count = 6;
            owner.core->id = 4;
            const IntrusivePtr<ChangedFieldsCircle> circle = New<ChangedFieldsCircle>();
            circle->radius = 3.0f;
            owner.shapes.push_back(circle);
            owner.shapes.push_back(New<ChangedFieldsCircle>());
        }

        template <typename T>
        void LoadFromXml(const T& original, T& target, DiagnosticsMode diagnostics = DiagnosticsMode::Off) {
            XmlSerializer serializer;
            serializer.BeginObject("object");
            SaveNonDefaultFields(serializer, original);
            serializer.EndObject();

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(serializer.SaveToString()));
            deserializer.SetDiagnostics(diagnostics);
            ASSERT_TRUE(deserializer.BeginObject("object"));
            target.Deserialize(deserializer);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors()) << deserializer.GetErrors().front().errorMessage.c_str();
        }

        template <typename T>
        Vector<uint8_t> ChangedBytes(const T& object) {
            BinarySerializer serializer;
            serializer.BeginObject("object");
            SaveNonDefaultFields(serializer, object);
            serializer.EndObject();
            return serializer.GetData();
        }

        template <typename T>
        void LoadFromBinary(const T& original, T& target) {
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(ChangedBytes(original)));
            ASSERT_TRUE(deserializer.BeginObject("object"));
            target.Deserialize(deserializer);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors()) << deserializer.GetErrors().front().errorMessage.c_str();
        }

        void ExpectBothRoundTrips(const ChangedFieldsOwner& original) {
            ChangedFieldsOwner fromXml;
            LoadFromXml(original, fromXml);
            EXPECT_TRUE(ReflectedEquals(original, fromXml));
            ChangedFieldsOwner fromBinary;
            LoadFromBinary(original, fromBinary);
            EXPECT_TRUE(ReflectedEquals(original, fromBinary));
        }

        /// The names of the attributes and child elements of @p fields, sorted
        Vector<String> NamesIn(pugi::xml_node fields) {
            Vector<String> names;
            for (const pugi::xml_attribute attribute : fields.attributes()) {
                names.emplace_back(attribute.name());
            }
            for (const pugi::xml_node child : fields.children()) {
                names.emplace_back(child.name());
            }
            eastl::sort(names.begin(), names.end());
            return names;
        }

        template <typename T>
        Vector<String> WrittenNames(const T& object) {
            XmlSerializer serializer;
            SaveNonDefaultFields(serializer, object);
            return NamesIn(serializer.GetRootNode());
        }

    }  // namespace

    TEST(ReflectedChangedFields, AnUntouchedObjectWritesOnlyWhatMustBeThere) {
        const ChangedFieldsOwner owner;
        // A required field, an engaged Optional and a flat one
        EXPECT_EQ(WrittenNames(owner), (Vector<String>{"bonus", "flatAmount", "serial"}));
        ExpectBothRoundTrips(owner);
    }

    TEST(ReflectedChangedFields, EveryShapeComesBackThroughXmlAndBinary) {
        ChangedFieldsOwner owner;
        Change(owner);
        ExpectBothRoundTrips(owner);
    }

    TEST(ReflectedChangedFields, AnOptionalEmptiedUnderAnEngagedDefaultStaysEmpty) {
        ChangedFieldsOwner owner;
        owner.bonus.reset();
        ChangedFieldsOwner loaded;
        LoadFromXml(owner, loaded);
        EXPECT_FALSE(loaded.bonus.has_value());
    }

    TEST(ReflectedChangedFields, ANestedStructIsComparedWithTheDefaultOfItsOwner) {
        ChangedFieldsOwner owner;
        owner.inner.first = 11;

        XmlSerializer serializer;
        SaveNonDefaultFields(serializer, owner);
        // `second` is the owner's 20, not the 2 of the struct's own type; the Optional inside is written all the same
        EXPECT_EQ(NamesIn(serializer.GetRootNode().child("inner")), (Vector<String>{"first", "maybe"}));

        ChangedFieldsOwner loaded;
        LoadFromXml(owner, loaded);
        EXPECT_EQ(loaded.inner.second, 20);
        ASSERT_TRUE(loaded.inner.maybe.has_value());
        ExpectBothRoundTrips(owner);
    }

    TEST(ReflectedChangedFields, AVectorEmptiedUnderAFilledDefaultStaysEmpty) {
        ChangedFieldsOwner owner;
        owner.filled.clear();
        ChangedFieldsOwner loaded;
        LoadFromBinary(owner, loaded);
        EXPECT_TRUE(loaded.filled.empty());
        ExpectBothRoundTrips(owner);
    }

    TEST(ReflectedChangedFields, AParentsFieldIsWrittenWhenItDiffers) {
        ChangedFieldsOwner owner;
        owner.level = 4;
        EXPECT_EQ(WrittenNames(owner), (Vector<String>{"bonus", "flatAmount", "level", "serial"}));
        ExpectBothRoundTrips(owner);
    }

    TEST(ReflectedChangedFields, ARequiredFieldIsThereForAStrictLoad) {
        const ChangedFieldsOwner owner;
        ChangedFieldsOwner loaded;
        LoadFromXml(owner, loaded, DiagnosticsMode::Error);
    }

    TEST(ReflectedChangedFields, AFactoryObjectThroughItsBaseIsComparedWithItsOwnType) {
        const IntrusivePtr<ChangedFieldsCircle> circle = New<ChangedFieldsCircle>();
        circle->radius = 2.0f;
        const ChangedFieldsShape& shape = *circle;
        EXPECT_EQ(WrittenNames(shape), (Vector<String>{"radius"}));

        const IntrusivePtr<ChangedFieldsCircle> loaded = New<ChangedFieldsCircle>();
        LoadFromXml(shape, static_cast<ChangedFieldsShape&>(*loaded));
        EXPECT_TRUE(ReflectedEquals(*circle, *loaded));
    }

    TEST(ReflectedChangedFields, ACountedObjectWithoutAFactoryIsComparedWithANewOne) {
        const IntrusivePtr<ChangedFieldsItem> item = New<ChangedFieldsItem>();
        item->count = 6;
        EXPECT_EQ(WrittenNames(*item), (Vector<String>{"count"}));
    }

    TEST(ReflectedChangedFields, ADerivedObjectNothingCanMakeIsWrittenWhole) {
        const ChangedFieldsOwner owner;
        const ChangedFieldsParent& parent = owner;
        XmlSerializer whole;
        owner.Serialize(whole);
        EXPECT_EQ(WrittenNames(parent), NamesIn(whole.GetRootNode()));
    }

    TEST(ReflectedChangedFields, ObjectsOfTwoTypesAreRefused) {
        const IntrusivePtr<ChangedFieldsCircle> circle = New<ChangedFieldsCircle>();
        const IntrusivePtr<ChangedFieldsShape> shape = New<ChangedFieldsShape>();
        XmlSerializer serializer;
        EXPECT_FALSE(SaveChangedFields(serializer, TypedRef::Of(*circle), TypedRef::Of(*shape)));
        EXPECT_TRUE(NamesIn(serializer.GetRootNode()).empty());
    }

    TEST(ReflectedChangedFields, TheBinaryOfAMostlyDefaultObjectIsSmaller) {
        ChangedFieldsOwner owner;
        owner.level = 4;
        BinarySerializer full;
        full.BeginObject("object");
        owner.Serialize(full);
        full.EndObject();
        EXPECT_LT(ChangedBytes(owner).size(), full.GetData().size());
    }

    class ReflectedChangedFieldsSave : public SaveFolderTest {};

    TEST_F(ReflectedChangedFieldsSave, ASlotOfChangedFieldsIsSmallerAndLoadsIntoAFreshState) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));
        ChangedFieldsOwner state;
        state.level = 4;
        state.filled.clear();
        state.bonus.reset();
        state.scores.emplace("iron"_intern, 5);

        ASSERT_TRUE(service.Save("full", kSchema, state).has_value());
        ASSERT_TRUE(service.Save("changed", kSchema, [&state](ISerializer& serializer) { SaveNonDefaultFields(serializer, state); }).has_value());
        const auto full = service.ReadSlot("full");
        const auto changed = service.ReadSlot("changed");
        ASSERT_TRUE(full.has_value() && changed.has_value());
        EXPECT_LT(changed->size(), full->size());

        ChangedFieldsOwner loaded;
        const auto info = service.Load("changed", kSchema, loaded);
        ASSERT_TRUE(info.has_value()) << info.error().detail.c_str();
        EXPECT_TRUE(ReflectedEquals(state, loaded));
    }

}  // namespace BECore::Tests
