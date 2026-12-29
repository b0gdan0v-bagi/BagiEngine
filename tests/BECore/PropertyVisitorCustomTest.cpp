#include <BECore/Math/Color.h>
#include <BECore/PropertyVisitorCustomTest.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/NullPropertyVisitor.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <Common/Printers.h>
#include <Generated/PropertyVisitorCustomTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    static_assert(FieldTypeId::Of<const Vec2>() == FieldTypeId::Of<Vec2>());
    static_assert(FieldTypeId::Of<UIColor>() != FieldTypeId::Of<Color>());
    static_assert(FieldTypeId::Of<Vector<int32_t>>() != FieldTypeId::Of<Vector<uint32_t>>());

    namespace {

        /// The calls the dispatch makes by default, by name
        class DefaultCalls : public NullPropertyVisitor {
        public:
            bool VisitEnum(StringView name, const StringView*, size_t, size_t&) override {
                Note("enum", name);
                return false;
            }
            bool BeginCompound(StringView name) override {
                Note("compound", name);
                return true;
            }
            void EndCompound() override {
                Note("end", "");
            }

            Vector<String> calls;

        protected:
            bool VisitValue(StringView name) override {
                Note("value", name);
                return false;
            }

        private:
            void Note(StringView kind, StringView name) {
                calls.push_back(Format("{} {}", kind, name));
            }
        };

        struct Offer {
            String name;
            FieldTypeId type;
            const void* value = nullptr;
        };

        /// Writes down every offer; takes them all when `take` is set, and says the value named `edit` changed after writing it
        class Offers : public DefaultCalls {
        public:
            bool VisitCustom(StringView name, FieldTypeId type, void* value, bool& changed) override {
                offers.push_back({String(name), type, value});
                if (take && name == edit) {
                    EXPECT_TRUE(type == FieldTypeId::Of<Vec2>());
                    static_cast<Vec2*>(value)->x = 5.0f;
                    changed = true;
                }
                return take;
            }

            Vector<Offer> offers;
            bool take = false;
            StringView edit;
        };

        CustomProbe MakeCustomProbe() {
            CustomProbe probe;
            probe.points = {Vec2{}};
            probe.maybe = Vec2{};
            return probe;
        }

        struct Pointed : RefCounted {
            bool AcceptPropertyVisitor(IPropertyVisitor& v) {
                return v.Visit("inside", inside);
            }

            int32_t inside = 0;
        };

    }  // namespace

    TEST(PropertyVisitorCustomTest, CompileTimeChecks) {}

    TEST(PropertyVisitorCustomTest, EnumsAndCompoundsAreOfferedUnderTheirOwnType) {
        CustomProbe probe = MakeCustomProbe();
        Offers visitor;
        probe.AcceptPropertyVisitor(visitor);

        const Vector<Offer> expected = {
            {"kind", FieldTypeId::Of<CustomProbeKind>(), &probe.kind},       {"offset", FieldTypeId::Of<Vec2>(), &probe.offset}, {"tint", FieldTypeId::Of<UIColor>(), &probe.tint},
            {"nested", FieldTypeId::Of<CustomProbeNested>(), &probe.nested}, {"[0]", FieldTypeId::Of<Vec2>(), &probe.points[0]}, {"maybe", FieldTypeId::Of<Vec2>(), &*probe.maybe},
        };
        ASSERT_EQ(visitor.offers.size(), expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            EXPECT_EQ(visitor.offers[i].name, expected[i].name);
            EXPECT_TRUE(visitor.offers[i].type == expected[i].type) << expected[i].name.c_str();
            EXPECT_EQ(visitor.offers[i].value, expected[i].value) << expected[i].name.c_str();
        }
    }

    TEST(PropertyVisitorCustomTest, ADeclinedOfferLeavesTheDefaultCalls) {
        CustomProbe probe = MakeCustomProbe();
        DefaultCalls plain;
        probe.AcceptPropertyVisitor(plain);
        Offers declining;
        probe.AcceptPropertyVisitor(declining);

        EXPECT_EQ(declining.calls, plain.calls);
        EXPECT_NE(eastl::find(plain.calls.begin(), plain.calls.end(), String("enum kind")), plain.calls.end());
        EXPECT_NE(eastl::find(plain.calls.begin(), plain.calls.end(), String("compound offset")), plain.calls.end());
    }

    TEST(PropertyVisitorCustomTest, ATakenValueGetsNoOtherCall) {
        CustomProbe probe = MakeCustomProbe();
        Offers visitor;
        visitor.take = true;
        EXPECT_FALSE(probe.AcceptPropertyVisitor(visitor));

        // What is left: the fields that are never offered, and the list that holds an offered element
        const Vector<String> left = {"value number", "value text", "compound points", "end "};
        EXPECT_EQ(visitor.calls, left);
    }

    TEST(PropertyVisitorCustomTest, TheChangeOfATakenValueComesBack) {
        for (const StringView name : {StringView("offset"), StringView("maybe")}) {
            CustomProbe probe = MakeCustomProbe();
            Offers visitor;
            visitor.take = true;
            visitor.edit = name;

            EXPECT_TRUE(probe.AcceptPropertyVisitor(visitor)) << String(name).c_str();
            EXPECT_EQ(name == "offset" ? probe.offset.x : probe.maybe->x, 5.0f) << String(name).c_str();
        }
    }

    TEST(PropertyVisitorCustomTest, TheObjectBehindAPointerIsNotOffered) {
        IntrusivePtr<Pointed> pointer = New<Pointed>();
        Offers visitor;
        visitor.take = true;
        PropVisit::Visit(visitor, pointer, "pointed");

        EXPECT_TRUE(visitor.offers.empty());
        const Vector<String> calls = {"compound pointed", "value inside", "end "};
        EXPECT_EQ(visitor.calls, calls);
    }

}  // namespace BECore::Tests
