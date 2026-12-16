// PatchListRuns over plain pugixml documents: which elements of a list a patch keeps, patches in place and makes again, and what stays around them.

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Widgets/XmlListPatch.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        struct Outcome {
            String text;
            int patchedInPlace = 0;
            int made = 0;
        };

        /// An element of the lists below is `<e id="x"/>`; the id is the text two forms are compared by. A patch in place sets the id, a made element is
        /// `<e id="x"/>` with nothing else, so a comment or an attribute that stays is the file's own
        Outcome Patch(StringView xml, const Vector<String>& now, const Vector<String>& was, bool dropFileElements = false, bool keyed = false) {
            pugi::xml_document document;
            EXPECT_TRUE(document.load_buffer(xml.data(), xml.size(), pugi::parse_default | pugi::parse_comments));
            pugi::xml_node root = document.document_element();
            pugi::xml_node holder = root.child("list");
            Vector<pugi::xml_node> files;
            for (pugi::xml_node child = holder.child("e"); child; child = child.next_sibling("e")) {
                files.push_back(child);
            }
            if (dropFileElements && !files.empty()) {
                files.pop_back();
            }
            // A key is the id up to its colon: `a:1` and `a:2` are one element before and after a change
            const auto keysOf = [](const Vector<String>& ids) {
                Vector<String> keys;
                for (const String& id : ids) {
                    keys.push_back(id.substr(0, id.find(':')));
                }
                return keys;
            };
            const Vector<String> nowKeys = keyed ? keysOf(now) : Vector<String>{};
            const Vector<String> wasKeys = keyed ? keysOf(was) : Vector<String>{};
            Outcome outcome;
            PatchListRuns(
                {now, was, files, nowKeys, wasKeys}, holder, [&] { return root.append_child("list"); },
                [&](size_t wasIndex, size_t nowIndex) {
                    files[wasIndex].attribute("id").set_value(now[nowIndex].c_str());
                    ++outcome.patchedInPlace;
                },
                [&](pugi::xml_node piece, size_t nowIndex) {
                    piece.append_child("e").append_attribute("id").set_value(now[nowIndex].c_str());
                    ++outcome.made;
                });
            StringXmlWriter writer;
            document.print(writer, "", pugi::format_raw | pugi::format_no_declaration);
            outcome.text = eastl::move(writer.text);
            return outcome;
        }

        Vector<String> Ids(std::initializer_list<const char*> ids) {
            Vector<String> list;
            for (const char* id : ids) {
                list.push_back(String(id));
            }
            return list;
        }

    }  // namespace

    TEST(XmlListPatchTest, EqualListsTouchNothing) {
        constexpr StringView kFile = R"(<r><list><!--a--><e id="a" x="1"/><!--b--><e id="b"/></list></r>)";

        const Outcome outcome = Patch(kFile, Ids({"a", "b"}), Ids({"a", "b"}));

        EXPECT_EQ(outcome.text, String(kFile));
        EXPECT_EQ(outcome.patchedInPlace + outcome.made, 0);
    }

    TEST(XmlListPatchTest, AnElementAddedAtTheHeadTheMiddleAndTheTailIsMadeThereAndTheRestStaysAsWritten) {
        constexpr StringView kFile = R"(<r><list><e id="b" x="1"/><!--k--><e id="c"/></list></r>)";

        EXPECT_EQ(Patch(kFile, Ids({"a", "b", "c"}), Ids({"b", "c"})).text, R"(<r><list><e id="a"/><e id="b" x="1"/><!--k--><e id="c"/></list></r>)");
        EXPECT_EQ(Patch(kFile, Ids({"b", "n", "c"}), Ids({"b", "c"})).text, R"(<r><list><e id="b" x="1"/><e id="n"/><!--k--><e id="c"/></list></r>)");
        EXPECT_EQ(Patch(kFile, Ids({"b", "c", "d"}), Ids({"b", "c"})).text, R"(<r><list><e id="b" x="1"/><!--k--><e id="c"/><e id="d"/></list></r>)");
    }

    TEST(XmlListPatchTest, AnElementIntoAnEmptyListMakesTheWrapperWhenItIsMissingAndUsesItWhenItIsThere) {
        EXPECT_EQ(Patch("<r/>", Ids({"a"}), Ids({})).text, R"(<r><list><e id="a"/></list></r>)");
        EXPECT_EQ(Patch("<r><list/></r>", Ids({"a", "b"}), Ids({})).text, R"(<r><list><e id="a"/><e id="b"/></list></r>)");
    }

    TEST(XmlListPatchTest, AnElementTakenOutOfTheHeadTheMiddleAndTheTailLeavesTheOthersAndTheirComments) {
        constexpr StringView kFile = R"(<r><list><e id="a"/><!--1--><e id="b"/><!--2--><e id="c"/></list></r>)";

        EXPECT_EQ(Patch(kFile, Ids({"b", "c"}), Ids({"a", "b", "c"})).text, R"(<r><list><!--1--><e id="b"/><!--2--><e id="c"/></list></r>)");
        EXPECT_EQ(Patch(kFile, Ids({"a", "c"}), Ids({"a", "b", "c"})).text, R"(<r><list><e id="a"/><!--1--><!--2--><e id="c"/></list></r>)");
        EXPECT_EQ(Patch(kFile, Ids({"a", "b"}), Ids({"a", "b", "c"})).text, R"(<r><list><e id="a"/><!--1--><e id="b"/><!--2--></list></r>)");
    }

    TEST(XmlListPatchTest, EveryElementTakenOutLeavesTheWrapperAndAnElementMadeAfterThatGoesInIt) {
        constexpr StringView kFile = R"(<r><list><e id="a"/><e id="b"/></list></r>)";

        EXPECT_EQ(Patch(kFile, Ids({}), Ids({"a", "b"})).text, "<r><list/></r>");
        EXPECT_EQ(Patch(kFile, Ids({"x"}), Ids({"a", "b"})).text, R"(<r><list><e id="x"/></list></r>)");
    }

    TEST(XmlListPatchTest, ARunOfOneLengthOnBothSidesIsPatchedInPlaceAndTheCommentsBetweenUntouchedElementsStay) {
        constexpr StringView kFile = R"(<r><list><e id="a"/><!--k--><e id="b" x="1"/><!--m--><e id="c"/></list></r>)";

        const Outcome outcome = Patch(kFile, Ids({"a", "B", "c"}), Ids({"a", "b", "c"}));

        EXPECT_EQ(outcome.text, R"(<r><list><e id="a"/><!--k--><e id="B" x="1"/><!--m--><e id="c"/></list></r>)");
        EXPECT_EQ(outcome.patchedInPlace, 1);
        EXPECT_EQ(outcome.made, 0);
    }

    TEST(XmlListPatchTest, TwoRunsBetweenCutsAreEachPatchedByTheirOwnLengths) {
        // a and e are the head and the tail, c is a cut: X replaces b in place, the run Y Z replaces d with another length
        constexpr StringView kFile = R"(<r><list><e id="a"/><e id="b" x="1"/><e id="c"/><e id="d"/><e id="e"/></list></r>)";

        const Outcome outcome = Patch(kFile, Ids({"a", "X", "c", "Y", "Z", "e"}), Ids({"a", "b", "c", "d", "e"}));

        EXPECT_EQ(outcome.text, R"(<r><list><e id="a"/><e id="X" x="1"/><e id="c"/><e id="Y"/><e id="Z"/><e id="e"/></list></r>)");
        EXPECT_EQ(outcome.patchedInPlace, 1);
        EXPECT_EQ(outcome.made, 2);
    }

    TEST(XmlListPatchTest, AnElementChangedAndAnotherAddedInOnePatch) {
        constexpr StringView kFile = R"(<r><list><e id="a"/><e id="b" x="1"/><!--k--><e id="c"/></list></r>)";

        const Outcome outcome = Patch(kFile, Ids({"a", "B", "c", "d"}), Ids({"a", "b", "c"}));

        EXPECT_EQ(outcome.text, R"(<r><list><e id="a"/><e id="B" x="1"/><!--k--><e id="c"/><e id="d"/></list></r>)");
        EXPECT_EQ(outcome.patchedInPlace, 1);
        EXPECT_EQ(outcome.made, 1);
    }

    TEST(XmlListPatchTest, AFileWhoseCountIsNotThatOfTheOlderFormIsLeftAsItIs) {
        constexpr StringView kFile = R"(<r><list><e id="a"/><e id="b"/></list></r>)";

        const Outcome outcome = Patch(kFile, Ids({"a", "c"}), Ids({"a", "b"}), true);

        EXPECT_EQ(outcome.text, String(kFile));
        EXPECT_EQ(outcome.patchedInPlace + outcome.made, 0);
    }

    TEST(XmlListPatchTest, AListTooLongForTheAlignmentIsOneRunAndNothingIsLost) {
        String file = "<r><list>";
        Vector<String> was;
        Vector<String> now;
        was.push_back("z0");
        was.push_back("z1");
        file += "<e id=\"z0\"/><e id=\"z1\"/>";
        now.push_back("x");
        // The elements both forms hold would be cut at by the alignment; the table of this size is refused, so they are made again
        for (int i = 0; i < 1100; ++i) {
            const String id = Format("m{}", i);
            was.push_back(id);
            now.push_back(id);
            file += Format("<e id=\"{}\"/>", id);
        }
        was.push_back("w");
        now.push_back("y");
        file += "<e id=\"w\"/></list></r>";

        const Outcome outcome = Patch(file, now, was);

        String expected = "<r><list><e id=\"x\"/>";
        for (int i = 0; i < 1100; ++i) {
            expected += Format("<e id=\"m{}\"/>", i);
        }
        expected += "<e id=\"y\"/></list></r>";
        EXPECT_EQ(outcome.text, expected);
        EXPECT_EQ(outcome.made, static_cast<int>(now.size()));
    }

    TEST(XmlListPatchTest, ARunOfUnequalLengthsKeepsTheElementsOfOneKeyAndMakesOnlyTheNewOnes) {
        constexpr StringView kFile = R"(<r><list><!--x--><e id="a:1" x="1"/><!--y--><e id="b:1"/></list></r>)";

        const Outcome added = Patch(kFile, Ids({"a:2", "n:1", "b:1"}), Ids({"a:1", "b:1"}), false, true);
        const Outcome removed = Patch(kFile, Ids({"b:2"}), Ids({"a:1", "b:1"}), false, true);

        EXPECT_EQ(added.text, R"(<r><list><!--x--><e id="a:2" x="1"/><e id="n:1"/><!--y--><e id="b:1"/></list></r>)");
        EXPECT_EQ(removed.text, R"(<r><list><!--x--><!--y--><e id="b:2"/></list></r>)");
        EXPECT_EQ(added.patchedInPlace, 1);
        EXPECT_EQ(added.made, 1);
        EXPECT_EQ(removed.patchedInPlace, 1);
        EXPECT_EQ(removed.made, 0);
        // With no keys the same run is taken out and made again
        const Outcome unkeyed = Patch(kFile, Ids({"a:2", "n:1", "b:1"}), Ids({"a:1", "b:1"}));
        EXPECT_EQ(unkeyed.text, R"(<r><list><!--x--><!--y--><e id="a:2"/><e id="n:1"/><e id="b:1"/></list></r>)");
    }

}  // namespace BECore::Tests
