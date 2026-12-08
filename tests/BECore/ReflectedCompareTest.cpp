// What ReflectedEquals and ReflectedHash tell apart in reflected objects (Reflection/Diff/ReflectedCompare.h).

#include "ReflectedCompareTest.h"

#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/Printers.h>
#include <Generated/ReflectedCompareTest.gen.hpp>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using namespace ReflectedCompareData;

    namespace {

        constexpr int32_t kManyKeys = 64;

        IntrusivePtr<CompareCircle> Circle(float size) {
            IntrusivePtr<CompareCircle> circle = New<CompareCircle>();
            circle->size = size;
            return circle;
        }

        /// Every field holds something; two calls share no object
        CompareFixture Filled() {
            CompareFixture fixture;
            fixture.inner.note = "inside";
            fixture.scores.emplace("alpha"_intern, 1);
            fixture.scores.emplace("beta"_intern, 2);
            fixture.labels.emplace(1, "one");
            fixture.extra = CompareInner{};
            fixture.choice = 4;
            fixture.shape = Circle(2.0f);
            fixture.shapes.push_back(Circle(3.0f));
            return fixture;
        }

        struct Difference {
            StringView what;
            void (*change)(CompareFixture& fixture);
        };

        constexpr Difference kDifferences[] = {
            {"a parent's field", [](CompareFixture& f) { f.level = 4; }},
            {"a field of a nested object", [](CompareFixture& f) { f.inner.note = "other"; }},
            {"a longer vector", [](CompareFixture& f) { f.values.push_back(3); }},
            {"the order of a vector", [](CompareFixture& f) { f.values = {2, 1}; }},
            {"a value of a hash map", [](CompareFixture& f) { f.scores["beta"_intern] = 3; }},
            {"a key of a hash map",
             [](CompareFixture& f) {
                 f.scores.erase("beta"_intern);
                 f.scores.emplace("gamma"_intern, 2);
             }},
            {"a value of a map", [](CompareFixture& f) { f.labels[1] = "uno"; }},
            {"an empty optional against an engaged default", [](CompareFixture& f) { f.extra.reset(); }},
            {"a value in an optional", [](CompareFixture& f) { f.extra->count = 2; }},
            {"the alternative of a variant", [](CompareFixture& f) { f.choice = std::monostate{}; }},
            {"the value of a variant", [](CompareFixture& f) { f.choice = 5; }},
            {"a null pointer", [](CompareFixture& f) { f.shape = nullptr; }},
            {"a field of a pointee", [](CompareFixture& f) { f.shape->id = 1; }},
            {"another derived type with the same fields",
             [](CompareFixture& f) {
                 IntrusivePtr<CompareSquare> square = New<CompareSquare>();
                 square->size = 2.0f;
                 f.shape = square;
             }},
            {"an element of a list of pointers", [](CompareFixture& f) { f.shapes.push_back(Circle(3.0f)); }},
            {"a float", [](CompareFixture& f) { f.ratio = 0.5f; }},
        };

        String XmlOf(const CompareFixture& fixture) {
            XmlSerializer serializer;
            serializer.BeginObject("fixture");
            fixture.Serialize(serializer);
            serializer.EndObject();
            return serializer.SaveToString();
        }

    }  // namespace

    TEST(ReflectedCompare, ObjectsFilledAlikeAreEqualAndHashAlike) {
        const CompareFixture left = Filled();
        const CompareFixture right = Filled();
        EXPECT_TRUE(ReflectedEquals(left, right));
        EXPECT_EQ(ReflectedHash(left), ReflectedHash(right));
    }

    TEST(ReflectedCompare, OneDifferenceIsSeen) {
        const CompareFixture original = Filled();
        for (const Difference& difference : kDifferences) {
            SCOPED_TRACE(difference.what.data());
            CompareFixture changed = Filled();
            difference.change(changed);
            EXPECT_FALSE(ReflectedEquals(original, changed));
            EXPECT_NE(ReflectedHash(original), ReflectedHash(changed));
        }
    }

    TEST(ReflectedCompare, TheHistoryOfAHashMapMeansNothing) {
        CompareFixture forward;
        CompareFixture backward;
        backward.scores.reserve(kManyKeys * 8);
        for (int32_t i = 0; i < kManyKeys; ++i) {
            forward.scores.emplace(PoolString::Intern(Format("compare key {}", i)), i);
            const int32_t j = kManyKeys - 1 - i;
            backward.scores.emplace(PoolString::Intern(Format("compare key {}", j)), j);
        }
        EXPECT_TRUE(ReflectedEquals(forward, backward));
        EXPECT_EQ(ReflectedHash(forward), ReflectedHash(backward));
        EXPECT_EQ(XmlOf(forward), XmlOf(backward));
    }

    TEST(ReflectedCompare, BothZerosAreOneValueAndSoIsEveryNaN) {
        CompareFixture left;
        CompareFixture right;
        left.ratio = -0.0f;
        EXPECT_TRUE(ReflectedEquals(left, right));
        left.ratio = std::numeric_limits<float>::quiet_NaN();
        right.ratio = -std::numeric_limits<float>::quiet_NaN();
        EXPECT_TRUE(ReflectedEquals(left, right));
    }

    TEST(ReflectedCompare, OnlyWhatSerializeWritesIsSeen) {
        CompareFixture left = Filled();
        CompareFixture right = Filled();
        left.unmarked = 9;
        left.shapes.push_back(IntrusivePtr<CompareShape>{});
        EXPECT_TRUE(ReflectedEquals(left, right));
    }

    TEST(ReflectedCompare, ABaseReferenceComparesTheDerivedObject) {
        const IntrusivePtr<CompareCircle> circle = Circle(2.0f);
        const IntrusivePtr<CompareCircle> same = Circle(2.0f);
        const IntrusivePtr<CompareCircle> larger = Circle(3.0f);
        const IntrusivePtr<CompareSquare> square = New<CompareSquare>();
        square->size = 2.0f;
        const CompareShape& base = *circle;
        EXPECT_TRUE(ReflectedEquals(base, static_cast<const CompareShape&>(*same)));
        EXPECT_FALSE(ReflectedEquals(base, static_cast<const CompareShape&>(*larger)));
        EXPECT_FALSE(ReflectedEquals(base, static_cast<const CompareShape&>(*square)));

        CompareFixture fixture = Filled();
        const CompareFixture other = Filled();
        const CompareParent& parent = fixture;
        EXPECT_TRUE(ReflectedEquals(parent, static_cast<const CompareParent&>(other)));
        fixture.values.clear();
        EXPECT_FALSE(ReflectedEquals(parent, static_cast<const CompareParent&>(other)));
    }

    TEST(ReflectedCompare, TheMacroGivesTheOperators) {
        CompareFixture left = Filled();
        const CompareFixture right = Filled();
        EXPECT_TRUE(left == right);
        left.shape->id = 1;
        EXPECT_TRUE(left != right);

        const IntrusivePtr<CompareCircle> circle = Circle(2.0f);
        const IntrusivePtr<CompareCircle> larger = Circle(3.0f);
        EXPECT_TRUE(static_cast<const CompareShape&>(*circle) != static_cast<const CompareShape&>(*larger));
    }

    TEST(ReflectedCompare, AFieldlessEventIsItsNameAlone) {
        EXPECT_TRUE(ReflectedEquals(CompareSignal{}, CompareSignal{}));
        EXPECT_NE(ReflectedHash(CompareSignal{}), ReflectedHash(CompareOtherSignal{}));
    }

    TEST(ReflectedCompare, TheHashOfAnObjectIsAStoredValue) {
        CompareGolden golden;
        golden.tag = "relic"_intern;
        golden.scores.emplace("wood"_intern, 12);
        golden.scores.emplace("iron"_intern, 5);
        // From the Python implementation of the encoding and of what Serialize writes for these fields
        EXPECT_EQ(ReflectedHash(golden), 0x7249e27e76ad93c1ull);
    }

}  // namespace BECore::Tests
