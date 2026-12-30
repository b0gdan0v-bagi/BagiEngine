// MergeFieldText over the XML of one field: what one writer changed of a common base, made over what another one left

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Edit/FieldTextMerge.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The merge on one line and without its XML declaration
        String Merged(const String& base, const String& mine, const String& theirs) {
            const String text = MergeFieldText(base, mine, theirs);
            pugi::xml_document saved;
            saved.load_buffer(text.data(), text.size());
            StringXmlWriter writer;
            saved.save(writer, "", pugi::format_raw | pugi::format_no_declaration);
            return eastl::move(writer.text);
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

        TEST(FieldTextMergeTest, APartThatStillHoldsItsDrawnValueTakesThatOfNow) {
            const String authored = R"(<style size="10" color="red" font="mono"/>)";
            const String drawn = R"(<style size="15" color="red" visible="false"/>)";
            const String text = R"(<style size="15" color="blue" visible="false"/>)";
            const String now = R"(<style size="12" color="red" font="mono"/>)";

            const String replaced = ReplaceDrawnParts(authored, drawn, text, now);

            EXPECT_EQ(Merged(replaced, replaced, replaced), R"(<style size="12" color="blue" font="mono"/>)");
            // A part written again since is the writer's
            const String written = R"(<style size="20" color="red"/>)";
            EXPECT_EQ(Merged(written, written, written), Merged(ReplaceDrawnParts(authored, drawn, written, now), written, written));
        }

        TEST(FieldTextMergeTest, AQuaternionStillAsDrawnIsReplacedOnlyAsAWhole) {
            const String authored = R"(<rotation x="0" y="0" z="0" w="1"/>)";
            const String drawn = R"(<rotation x="0" y="1" z="0" w="0"/>)";
            const String now = R"(<rotation x="0" y="0" z="1" w="0"/>)";
            // One member written by the person: the others of the drawn turn are not taken from it
            const String text = R"(<rotation x="0.5" y="1" z="0" w="0"/>)";

            const String held = ReplaceDrawnParts(authored, drawn, drawn, now);
            const String written = ReplaceDrawnParts(authored, drawn, text, now);

            EXPECT_EQ(Merged(held, held, held), now);
            EXPECT_EQ(Merged(written, written, written), text);
        }

        TEST(FieldTextMergeTest, WhereTheElementsDifferOnlyTheTextAsDrawnIsReplaced) {
            const String authored = R"(<list><item value="1"/></list>)";
            const String drawn = R"(<list><item value="2"/><item value="3"/></list>)";
            const String text = R"(<list><item value="4"/><item value="3"/></list>)";
            const String now = R"(<list><item value="5"/></list>)";

            EXPECT_EQ(ReplaceDrawnParts(authored, drawn, drawn, now), now);
            EXPECT_EQ(ReplaceDrawnParts(authored, drawn, text, now), text);
        }

    }  // namespace

}  // namespace BECore::Tests
