// The ops ReflectedDiff makes of two objects (Reflection/Diff/ReflectedPatch.h): which places it names, and the patch as a stored value.

#include <BECore/RefCounted/New.h>
#include <BECore/ReflectedPatchTestTypes.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ReflectedPatchTestTypes.gen.hpp>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using namespace ReflectedPatchData;

    namespace {

        IntrusivePtr<PatchCircle> Circle(float radius) {
            IntrusivePtr<PatchCircle> circle = New<PatchCircle>();
            circle->radius = radius;
            return circle;
        }

        IntrusivePtr<PatchNode> Chain(int32_t length) {
            IntrusivePtr<PatchNode> head;
            for (int32_t i = 0; i < length; ++i) {
                IntrusivePtr<PatchNode> node = New<PatchNode>();
                node->next = head;
                head = node;
            }
            return head;
        }

        PatchNode& Deepest(PatchNode& head) {
            PatchNode* node = &head;
            while (node->next) {
                node = node->next.Get();
            }
            return *node;
        }

        /// Every field holds something; two calls share no object
        PatchFixture Filled() {
            PatchFixture fixture;
            fixture.numbers = {1, 2, 3};
            fixture.inners.resize(2);
            fixture.slots = {1, 2, 3};
            fixture.triple = {4, 5, 6};
            fixture.scores.emplace("a"_intern, 1);
            fixture.scores.emplace("b"_intern, 2);
            fixture.byName.emplace("x", PatchInner{});
            fixture.labels.emplace(2, "two");
            fixture.few.insert({1, 10});
            fixture.few.insert({2, 20});
            fixture.few.insert({3, 30});
            fixture.extra = PatchInner{};
            fixture.limit = 5;
            fixture.maybeList = Vector<int32_t>{1};
            fixture.choice = PatchInner{};
            fixture.shape = Circle(2.0f);
            fixture.shapes.push_back(Circle(3.0f));
            fixture.tree = Chain(2);
            fixture.views.resize(1);
            fixture.views[0].width = 10.0f;
            fixture.views[0].height = 10.0f;
            return fixture;
        }

        String Describe(const ReflectedPatch& patch) {
            String text;
            for (const ReflectedPatchOp& op : patch.ops) {
                if (!text.empty()) {
                    text += "; ";
                }
                AppendFormat(text, "{} {}", EnumUtils<PatchOpKind>::ToString(op.kind), op.path);
            }
            return text;
        }

        struct Change {
            StringView ops;
            void (*apply)(PatchFixture& fixture);
        };

        constexpr Change kChanges[] = {
            {"Set level", [](PatchFixture& f) { f.level = 2; }},
            {"Set number", [](PatchFixture& f) { f.number = 7; }},
            {"Set text", [](PatchFixture& f) { f.text = "words"; }},
            {"Set mode", [](PatchFixture& f) { f.mode = PatchMode::Auto; }},
            {"Set secret; Set stamp",
             [](PatchFixture& f) {
                 f.secret = 1;
                 f.stamp = 2;
             }},
            {"Set inner.note", [](PatchFixture& f) { f.inner.note = "x"; }},
            {"Set numbers[1]", [](PatchFixture& f) { f.numbers[1] = 9; }},
            {"Remove numbers[1]", [](PatchFixture& f) { f.numbers.erase(f.numbers.begin() + 1); }},
            {"Insert numbers[1]", [](PatchFixture& f) { f.numbers.insert(f.numbers.begin() + 1, 9); }},
            {"Remove numbers[2]; Remove numbers[1]", [](PatchFixture& f) { f.numbers = {1}; }},
            {"Insert numbers[3]; Insert numbers[4]",
             [](PatchFixture& f) {
                 f.numbers.push_back(4);
                 f.numbers.push_back(5);
             }},
            {"Set numbers[1]; Remove numbers[2]", [](PatchFixture& f) { f.numbers = {1, 9}; }},
            {"Set inners[1].count", [](PatchFixture& f) { f.inners[1].count = 4; }},
            {"Set slots[1]", [](PatchFixture& f) { f.slots[1] = 9; }},
            {"Set triple[2]", [](PatchFixture& f) { f.triple[2] = 9; }},
            {"Set scores[\"b\"]", [](PatchFixture& f) { f.scores["b"_intern] = 9; }},
            {"Remove scores[\"a\"]; Insert scores[\"c\"]",
             [](PatchFixture& f) {
                 f.scores.erase("a"_intern);
                 f.scores.emplace("c"_intern, 3);
             }},
            {"Set scores", [](PatchFixture& f) { f.scores.emplace("two\nlines"_intern, 3); }},
            {"Set byName[\"x\"].count", [](PatchFixture& f) { f.byName["x"].count = 4; }},
            {"Insert byName[\"say \\\"a\\\\b\\\"\"]", [](PatchFixture& f) { f.byName.emplace("say \"a\\b\"", PatchInner{}); }},
            {"Set labels[2]", [](PatchFixture& f) { f.labels[2] = "deux"; }},
            {"Insert labels[\"-4\"]", [](PatchFixture& f) { f.labels.emplace(-4, "minus"); }},
            {"Remove few[2]; Insert few[7]",
             [](PatchFixture& f) {
                 f.few.erase(2);
                 f.few.insert({7, 70});
             }},
            {"Set extra", [](PatchFixture& f) { f.extra.reset(); }},
            {"Set extra.count", [](PatchFixture& f) { f.extra->count = 2; }},
            {"Set limit", [](PatchFixture& f) { f.limit = 6; }},
            {"Insert maybeList[1]", [](PatchFixture& f) { f.maybeList->push_back(2); }},
            {"Set couple.first", [](PatchFixture& f) { f.couple.first = 3; }},
            {"Set couple.second.count", [](PatchFixture& f) { f.couple.second.count = 3; }},
            {"Set choice.value.count", [](PatchFixture& f) { std::get<PatchInner>(f.choice).count = 3; }},
            {"Set choice", [](PatchFixture& f) { f.choice = 3; }},
            {"Set shape", [](PatchFixture& f) { f.shape.Reset(); }},
            {"Set shape.radius", [](PatchFixture& f) { f.shape->Cast<PatchCircle>()->radius = 4.0f; }},
            {"Set shape", [](PatchFixture& f) { f.shape = New<PatchBox>(); }},
            {"Set shapes[0].id", [](PatchFixture& f) { f.shapes[0]->id = 4; }},
            {"Set shapes[0]", [](PatchFixture& f) { f.shapes[0] = New<PatchBox>(); }},
            {"Insert shapes[0]", [](PatchFixture& f) { f.shapes.insert(f.shapes.begin(), IntrusivePtr<PatchShape>(New<PatchBox>())); }},
            {"Set tree.next.value", [](PatchFixture& f) { f.tree->next->value = 4; }},
            {"Set tree.next.next", [](PatchFixture& f) { f.tree->next->next = New<PatchNode>(); }},
            {"Insert nodes[0]", [](PatchFixture& f) { f.nodes.push_back({}); }},
            {"Set views", [](PatchFixture& f) { f.views[0].width = 20.0f; }},
            // What saves the same is no change
            {"", [](PatchFixture& f) { f.ratio = -0.0f; }},
            {"", [](PatchFixture& f) { f.unmarked = 4; }},
            {"", [](PatchFixture& f) { f.shapes.push_back({}); }},
        };

        ReflectedPatch Required(const PatchFixture& from, const PatchFixture& to) {
            return Require(ReflectedDiff(from, to));
        }

    }  // namespace

    TEST(ReflectedDiffTest, NamesTheDeepestPlaceThatDiffers) {
        for (const Change& change : kChanges) {
            const PatchFixture from = Filled();
            PatchFixture to = Filled();
            change.apply(to);

            const ReflectedPatch patch = Required(from, to);

            EXPECT_EQ(Describe(patch), String(change.ops));
            EXPECT_EQ(patch.ops.empty(), ReflectedEquals(from, to)) << String(change.ops).c_str();
        }
    }

    TEST(ReflectedDiffTest, TwoObjectsAreLeftAsTheyWere) {
        const PatchFixture from = Filled();
        PatchFixture to;
        to.scores.emplace("z"_intern, 1);
        const uint64_t fromHash = ReflectedHash(from);
        const uint64_t toHash = ReflectedHash(to);

        const ReflectedPatch patch = Required(from, to);

        EXPECT_FALSE(patch.ops.empty());
        EXPECT_EQ(patch.type, String("PatchFixture"));
        EXPECT_EQ(ReflectedHash(from), fromHash);
        EXPECT_EQ(ReflectedHash(to), toHash);
    }

    TEST(ReflectedDiffTest, TheTextOfAValueIsAStoredFormat) {
        const PatchFixture from;
        PatchFixture to;
        to.number = 7;
        to.shape = Circle(2.5f);
        to.numbers = {3};

        const ReflectedPatch patch = Required(from, to);

        ASSERT_EQ(Describe(patch), String("Set number; Insert numbers[0]; Set shape"));
        EXPECT_EQ(patch.ops[0].before, String("<root v=\"0\"/>"));
        EXPECT_EQ(patch.ops[0].after, String("<root v=\"7\"/>"));
        EXPECT_EQ(patch.ops[1].before, String(""));
        EXPECT_EQ(patch.ops[1].after, String("<root v=\"3\"/>"));
        EXPECT_EQ(patch.ops[2].before, String("<root/>"));
        EXPECT_EQ(patch.ops[2].after, String("<root><v type=\"PatchCircle\" id=\"0\" radius=\"2.5\"/></root>"));
    }

    TEST(ReflectedDiffTest, ATreeDeeperThanAPathIsSetWhereThePathEnds) {
        constexpr int32_t kDepth = static_cast<int32_t>(PropertyPathLimits::kMaxPathSegments) + 8;
        PatchFixture from;
        from.tree = Chain(kDepth);
        PatchFixture to;
        to.tree = Chain(kDepth);
        Deepest(*to.tree).value = 4;

        const ReflectedPatch patch = Required(from, to);

        ASSERT_EQ(patch.ops.size(), 1u);
        EXPECT_EQ(patch.ops[0].kind, PatchOpKind::Set);
        const PropertyPath path = Require(ParsePropertyPath(patch.ops[0].path));
        EXPECT_EQ(path.segments.size(), PropertyPathLimits::kMaxPathSegments);
    }

    TEST(ReflectedDiffTest, ATextThatIsNeverReadBackIsNoPartOfAPatch) {
        PatchViews from;
        from.items.resize(1);
        PatchViews to;
        to.items.resize(1);
        to.title = TextView{"other"};
        to.items[0].label = TextView{"other"};

        const ReflectedPatch patch = Require(ReflectedDiff(from, to));

        EXPECT_FALSE(ReflectedEquals(from, to));
        EXPECT_EQ(Describe(patch), String(""));
    }

    TEST(ReflectedDiffTest, WhatCannotBeSaidIsAnError) {
        const PatchCircle circle;
        const PatchBox box;
        const auto types = ReflectedDiff<PatchShape>(circle, box);
        ASSERT_FALSE(types.has_value());
        EXPECT_EQ(types.error().code, PatchErrorCode::TypeMismatch);

        const PatchFixture from;
        PatchFixture to;
        to.number = 1;
        to.text = String("cut\0short", 9);
        const auto cut = ReflectedDiff(from, to);
        ASSERT_FALSE(cut.has_value());
        EXPECT_EQ(cut.error().code, PatchErrorCode::BadValue);
        EXPECT_EQ(cut.error().op, 1u);
    }

    TEST(ReflectedDiffTest, APatchIsKeptThroughXmlAndBinary) {
        const PatchFixture from = Filled();
        PatchFixture to;
        to.text = "line one\nline two\t<&\"'> \xD1\x8F";
        to.ratio = std::numeric_limits<float>::quiet_NaN();
        const ReflectedPatch patch = Required(from, to);

        XmlSerializer xml;
        patch.Serialize(xml);
        XmlDeserializer fromXml;
        ASSERT_TRUE(fromXml.LoadFromString(xml.SaveToString()));
        ReflectedPatch readXml;
        readXml.Deserialize(fromXml);
        EXPECT_FALSE(fromXml.HasErrors());
        EXPECT_TRUE(ReflectedEquals(patch, readXml));

        BinarySerializer binary;
        patch.Serialize(binary);
        BinaryDeserializer fromBinary;
        ASSERT_TRUE(fromBinary.LoadFromBuffer(binary.GetData()));
        ReflectedPatch readBinary;
        readBinary.Deserialize(fromBinary);
        EXPECT_FALSE(fromBinary.HasErrors());
        EXPECT_TRUE(ReflectedEquals(patch, readBinary));
    }

}  // namespace BECore::Tests
