// MergeFieldText over the XML of one field: what one writer changed of a common base, made over what another one left

#include <BECore/Edit/FieldTextMerge.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The merge without the XML declaration that its writer puts ahead of the element
        String Merged(const String& base, const String& mine, const String& theirs) {
            String text = MergeFieldText(base, mine, theirs);
            const size_t declared = text.find("?>");
            return declared == String::npos ? text : text.substr(declared + 2);
        }

        TEST(FieldTextMergeTest, TwoWritersOfDifferentAttributesKeepBoth) {
            const String base = R"(<style size="10" color="red"><rect x="1" y="2"/></style>)";
            const String mine = R"(<style size="10" color="red"><rect x="5" y="2"/></style>)";
            const String theirs = R"(<style size="30" color="red"><rect x="1" y="2"/></style>)";
            EXPECT_EQ(Merged(base, mine, theirs), R"(<style size="30" color="red"><rect x="5" y="2"/></style>)");
        }

        TEST(FieldTextMergeTest, AQuaternionMineChangedIsTakenWhole) {
            const String base = R"(<rotation x="0" y="0" z="0" w="1"/>)";
            const String mine = R"(<rotation x="0" y="1" z="0" w="0"/>)";
            const String theirs = R"(<rotation x="1" y="0" z="0" w="0"/>)";
            EXPECT_EQ(Merged(base, mine, theirs), mine);
            // One that mine left alone stays with the other writer
            EXPECT_EQ(Merged(base, base, theirs), theirs);
        }

        TEST(FieldTextMergeTest, MineIsTheAnswerWhereTheElementsDiffer) {
            const String base = R"(<list><item value="1"/></list>)";
            const String mine = R"(<list><item value="2"/></list>)";
            const String longer = R"(<list><item value="1"/><item value="3"/></list>)";
            const String renamed = R"(<list><entry value="1"/></list>)";
            EXPECT_EQ(Merged(base, mine, longer), mine);
            EXPECT_EQ(Merged(base, mine, renamed), mine);
            EXPECT_EQ(Merged(longer, mine, base), mine);
        }

        TEST(FieldTextMergeTest, AnAttributeMineDroppedIsGone) {
            const String base = R"(<style size="10" font="mono"/>)";
            const String mine = R"(<style size="10"/>)";
            const String theirs = R"(<style size="30" font="mono"/>)";
            EXPECT_EQ(Merged(base, mine, theirs), R"(<style size="30"/>)");
        }

    }  // namespace

}  // namespace BECore::Tests
