#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Types/Types.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        void Parse(pugi::xml_document& out, const char* text) {
            ASSERT_TRUE(out.load_string(text, pugi::parse_default | pugi::parse_comments)) << text;
        }

        /// The `<node>` elements of the list @p list, each before the ones of its `<children>`
        void CollectNodes(pugi::xml_node list, Vector<pugi::xml_node>& out) {
            for (pugi::xml_node node = list.child("node"); node; node = node.next_sibling("node")) {
                out.push_back(node);
                CollectNodes(node.child("children"), out);
            }
        }

        String Text(const char* xml) {
            pugi::xml_document document;
            Parse(document, xml);
            return XmlFieldDiff::CompactText(document.document_element());
        }

        /**
         * The text of the `<scene>` @p file patched to @p current. @p loaded is the normal form of what @p file loads as: its n-th node,
         * counted with the nested ones, is that of the n-th node of the file, and `<node nothing="true"/>` is one that loads as nothing.
         */
        String Patched(const char* file, const char* loaded, const char* current) {
            pugi::xml_document target;
            pugi::xml_document base;
            pugi::xml_document wanted;
            Parse(target, file);
            Parse(base, loaded);
            Parse(wanted, current);
            Vector<pugi::xml_node> fileNodes;
            Vector<pugi::xml_node> loadedNodes;
            CollectNodes(target.document_element().child("nodes"), fileNodes);
            CollectNodes(base.document_element().child("nodes"), loadedNodes);
            EXPECT_EQ(fileNodes.size(), loadedNodes.size());

            PatchSceneElement(target.document_element(), wanted.document_element(), base.document_element(), [&](pugi::xml_node fileNode, pugi::xml_node out) {
                const auto found = eastl::find(fileNodes.begin(), fileNodes.end(), fileNode);
                if (found == fileNodes.end()) {
                    ADD_FAILURE() << "asked for a node that is not one of the file";
                    return false;
                }
                const pugi::xml_node normal = loadedNodes[static_cast<size_t>(found - fileNodes.begin())];
                if (normal.attribute("nothing")) {
                    return false;
                }
                out.append_copy(normal);
                return true;
            });
            return XmlFieldDiff::CompactText(target.document_element());
        }

        // Written by hand: explicit defaults, its own attribute order, comments, a color as an attribute
        constexpr const char* kFile = R"(<scene name="Main" type="Scene" viewWidth="840">
  <!-- the board -->
  <nodes>
    <!-- drawn first -->
    <node layer="-1" name="Board">
      <components>
        <!-- where it is -->
        <component y="0" x="10" type="Transform"/>
        <component color="1,2,3,4" type="Quad"/>
      </components>
    </node>
    <node name="Piece" layer="0"/>
    <!-- the end -->
  </nodes>
</scene>)";

        constexpr const char* kLoaded = R"(<scene type="Scene" name="Main" viewWidth="840"><nodes>
  <node name="Board" layer="-1"><components>
    <component type="Transform" x="10"/>
    <component type="Quad"><color r="1" g="2" b="3" a="4"/></component>
  </components></node>
  <node name="Piece"/>
</nodes></scene>)";

        // Three nodes with a comment each, and one comment that belongs to none
        constexpr const char* kThreeFile = R"(<scene name="Main"><nodes>
  <!-- A -->
  <node name="A" layer="0"/>
  <!-- B -->
  <!-- B again -->
  <node name="B" layer="0"/>
  <!-- C -->
  <node name="C" layer="0"/>
  <!-- after all -->
</nodes></scene>)";

        constexpr const char* kThreeLoaded = R"(<scene name="Main"><nodes><node name="A"/><node name="B"/><node name="C"/></nodes></scene>)";

    }  // namespace

    TEST(SceneElementPatchTest, ASceneThatDidNotChangeIsNotTouched) {
        EXPECT_EQ(Patched(kFile, kLoaded, kLoaded), Text(kFile));
    }

    TEST(SceneElementPatchTest, OnlyTheChangedFieldsAreEditedWhereTheyStand) {
        const char* current = R"(<scene type="Scene" name="Main" viewWidth="900"><nodes>
  <node name="Board" layer="-1"><components>
    <component type="Transform" x="11"/>
    <component type="Quad"><color r="9" g="2" b="3" a="4"/></component>
  </components></node>
  <node name="Piece" layer="2"/>
</nodes></scene>)";

        // The color changes its spelling to the one of the normal form, and is there once
        EXPECT_EQ(Patched(kFile, kLoaded, current), Text(R"(<scene name="Main" type="Scene" viewWidth="900">
  <!-- the board -->
  <nodes>
    <!-- drawn first -->
    <node layer="-1" name="Board">
      <components>
        <!-- where it is -->
        <component y="0" x="11" type="Transform"/>
        <component type="Quad"><color r="9" g="2" b="3" a="4"/></component>
      </components>
    </node>
    <node name="Piece" layer="2"/>
    <!-- the end -->
  </nodes>
</scene>)"));
    }

    TEST(SceneElementPatchTest, AFieldThatIsBackAtItsDefaultLeavesTheElement) {
        const char* current = R"(<scene type="Scene" name="Main"><nodes>
  <node name="Board"><components>
    <component type="Transform"/>
    <component type="Quad"><color r="1" g="2" b="3" a="4"/></component>
  </components></node>
  <node name="Piece"/>
</nodes></scene>)";

        EXPECT_EQ(Patched(kFile, kLoaded, current), Text(R"(<scene name="Main" type="Scene">
  <!-- the board -->
  <nodes>
    <!-- drawn first -->
    <node name="Board">
      <components>
        <!-- where it is -->
        <component y="0" type="Transform"/>
        <component color="1,2,3,4" type="Quad"/>
      </components>
    </node>
    <node name="Piece" layer="0"/>
    <!-- the end -->
  </nodes>
</scene>)"));
    }

    TEST(SceneElementPatchTest, TheCommentsAboveANodeMoveWithIt) {
        const char* current = R"(<scene name="Main"><nodes><node name="C"/><node name="A"/><node name="B"/></nodes></scene>)";

        EXPECT_EQ(Patched(kThreeFile, kThreeLoaded, current), Text(R"(<scene name="Main"><nodes>
  <!-- C -->
  <node name="C" layer="0"/>
  <!-- A -->
  <node name="A" layer="0"/>
  <!-- B -->
  <!-- B again -->
  <node name="B" layer="0"/>
  <!-- after all -->
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, ARemovedNodeTakesItsCommentsAndANewOneStandsAtItsPlace) {
        const char* current = R"(<scene name="Main"><nodes>
  <node name="A"/>
  <node name="New"><components><component type="Transform"/></components></node>
  <node name="C"/>
  <node name="Last"><components><component type="Quad"/></components></node>
</nodes></scene>)";

        EXPECT_EQ(Patched(kThreeFile, kThreeLoaded, current), Text(R"(<scene name="Main"><nodes>
  <!-- A -->
  <node name="A" layer="0"/>
  <node name="New"><components><component type="Transform"/></components></node>
  <!-- C -->
  <node name="C" layer="0"/>
  <node name="Last"><components><component type="Quad"/></components></node>
  <!-- after all -->
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, ARenamedNodeKeepsItsElement) {
        // B has another name and C is gone: the components tell which element is the renamed one
        const char* file = R"(<scene name="Main"><nodes>
  <!-- B -->
  <node name="B" layer="0"><components><component type="Quad"/></components></node>
  <node name="C"><components><component type="Transform"/></components></node>
</nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes>
  <node name="B"><components><component type="Quad"/></components></node>
  <node name="C"><components><component type="Transform"/></components></node>
</nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node name="Renamed"><components><component type="Quad"/></components></node></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes>
  <!-- B -->
  <node name="Renamed" layer="0"><components><component type="Quad"/></components></node>
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, SiblingsOfOneNameKeepTheirOwnElements) {
        const char* file = R"(<scene name="Main"><nodes>
  <!-- left -->
  <node name="Piece" layer="1"/>
  <!-- right -->
  <node name="Piece" layer="2" tag="0"/>
</nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes><node name="Piece" layer="1"/><node name="Piece" layer="2"/></nodes></scene>)";
        // Swapped, and the one that was first changed: the unchanged one is found by what it holds, before the names are matched
        const char* current = R"(<scene name="Main"><nodes><node name="Piece" layer="2"/><node name="Piece" layer="4"/></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes>
  <!-- right -->
  <node name="Piece" layer="2" tag="0"/>
  <!-- left -->
  <node name="Piece" layer="4"/>
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, ComponentsFollowTheCurrentOrderAndOneThatDoesNotLoadStays) {
        const char* file = R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="Transform" x="0"/>
  <!-- stays here -->
  <component type="NotInThisBuild" a="1"/>
  <component type="Quad" blend="Alpha"/>
  <component type="Text"/>
</components></node></nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="Transform"/><component type="Quad"/><component type="Text"/>
</components></node></nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="Quad"/><component type="Transform" x="5"/><component type="Clip"/>
</components></node></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="Quad" blend="Alpha"/>
  <component type="Transform" x="5"/>
  <component type="Clip"/>
  <!-- stays here -->
  <component type="NotInThisBuild" a="1"/>
</components></node></nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, NestedChildrenArePatchedAndEmptiedListsGo) {
        const char* file = R"(<scene name="Main"><nodes>
  <node name="Left"><children>
    <node name="Inner" layer="0"><children><node name="Deep"/></children></node>
  </children></node>
  <node name="Right"><components><component type="Quad"/></components></node>
  <node name="Empty"><children/></node>
</nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes>
  <node name="Left"><children>
    <node name="Inner"><children><node name="Deep"/></children></node>
  </children></node>
  <node name="Right"><components><component type="Quad"/></components></node>
  <node name="Empty"/>
</nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes>
  <node name="Left"><children>
    <node name="Inner" layer="7"/>
  </children></node>
  <node name="Right"><children><node name="Moved"/></children></node>
  <node name="Empty" layer="1"/>
</nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes>
  <node name="Left"><children>
    <node name="Inner" layer="7"/>
  </children></node>
  <node name="Right"><children><node name="Moved"/></children></node>
  <node name="Empty" layer="1"><children/></node>
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, ANewComponentListStandsBeforeTheChildren) {
        const char* file = R"(<scene name="Main"><nodes><node name="A"><children><node name="B"/></children></node></nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node name="A"><components><component type="Quad"/></components><children><node name="B"/></children></node></nodes></scene>)";

        EXPECT_EQ(Patched(file, file, current), Text(current));
    }

    TEST(SceneElementPatchTest, ASceneWithoutANodeListGetsOneOnlyForANode) {
        const char* empty = R"(<scene name="Main"/>)";
        const char* loaded = R"(<scene name="Main"><nodes/></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node name="A"/></nodes></scene>)";

        EXPECT_EQ(Patched(empty, loaded, loaded), Text(empty));
        EXPECT_EQ(Patched(empty, loaded, current), Text(current));
    }

    TEST(SceneElementPatchTest, ANodeThatLoadsAsNothingIsRemoved) {
        const char* file = R"(<scene name="Main"><nodes><node ref="nodes/Gone"/><node name="A" layer="0"/></nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes><node nothing="true"/><node name="A"/></nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node name="A"/></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes><node name="A" layer="0"/></nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, AnOverrideIsEditedWhereItIsAndOneTheAuthorWroteStays) {
        // The Transform override repeats `y` of the node file, so the normal form of the reference has `x` alone
        const char* file = R"(<scene name="Main"><nodes>
  <node layer="3" ref="nodes/Box" name="Box">
    <components>
      <component type="Transform" y="2" x="100"/>
      <component type="Quad" color="9,9,9,9"/>
    </components>
  </node>
</nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes>
  <node ref="nodes/Box" layer="3"><components>
    <component type="Transform" x="100"/>
    <component type="Quad"><color r="9" g="9" b="9" a="9"/></component>
  </components></node>
</nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes>
  <node ref="nodes/Box" name="Crate" layer="3"><components>
    <component type="Transform" x="101" width="5"/>
    <component type="Quad"><color r="8" g="9" b="9" a="9"/></component>
    <component type="Text" text="hi"/>
  </components></node>
</nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes>
  <node layer="3" ref="nodes/Box" name="Crate">
    <components>
      <component type="Transform" y="2" x="101" width="5"/>
      <component type="Quad"><color r="8" g="9" b="9" a="9"/></component>
      <component type="Text" text="hi"/>
    </components>
  </node>
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, AnOverrideThatNoLongerDiffersIsRemoved) {
        const char* file = R"(<scene name="Main"><nodes>
  <node ref="nodes/Box" name="BoxB"><components>
    <component type="Transform" y="2" x="100"/>
    <component type="Quad" color="9,9,9,9"/>
  </components></node>
  <node ref="nodes/Box" layer="3"><components><component type="Quad" color="9,9,9,9"/></components></node>
</nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes>
  <node ref="nodes/Box" name="BoxB"><components>
    <component type="Transform" x="100"/>
    <component type="Quad"><color r="9" g="9" b="9" a="9"/></component>
  </components></node>
  <node ref="nodes/Box" layer="3"><components><component type="Quad"><color r="9" g="9" b="9" a="9"/></component></components></node>
</nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node ref="nodes/Box" name="BoxB"/><node ref="nodes/Box"/></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(R"(<scene name="Main"><nodes>
  <node ref="nodes/Box" name="BoxB"><components><component type="Transform" y="2"/></components></node>
  <node ref="nodes/Box"/>
</nodes></scene>)"));
    }

    TEST(SceneElementPatchTest, AnInlineNodeNeverTakesTheElementOfAReference) {
        const char* file = R"(<scene name="Main"><nodes>
  <!-- the instance -->
  <node ref="nodes/Box" name="Box"/>
</nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes><node ref="nodes/Box"/></nodes></scene>)";
        const char* current = R"(<scene name="Main"><nodes><node name="Box"><components><component type="Quad"/></components></node></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, current), Text(current));
    }

}  // namespace BECore::Tests
