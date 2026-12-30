#include <BECore/Format/Format.h>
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

        /// A scene whose one node is a reference with @p body
        String Reference(const char* body) {
            return "<scene name=\"Main\"><nodes><node ref=\"nodes/Box\">{}</node></nodes></scene>"_format(body);
        }

        /// Patched for a scene of one reference, each side given by the body of the reference
        String PatchedReference(const char* file, const char* loaded, const char* current) {
            return Patched(Reference(file).c_str(), Reference(loaded).c_str(), Reference(current).c_str());
        }

        String ReferenceText(const char* body) {
            return Text(Reference(body).c_str());
        }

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

    TEST(SceneElementPatchTest, ScriptsOfANodeKeepTheirElementsByTheirFiles) {
        const char* file = R"(<scene name="Main"><nodes><node name="A"><components>
  <!-- walks -->
  <component type="ScriptComponent" script="walk" speed="1"/>
  <!-- hurts -->
  <component type="ScriptComponent" script="hurt" power="1"/>
</components></node></nodes></scene>)";
        const char* loaded = R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="ScriptComponent" script="walk" speed="1"/><component type="ScriptComponent" script="hurt" power="1"/>
</components></node></nodes></scene>)";
        const char* reordered = R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="ScriptComponent" script="hurt" power="2"/><component type="ScriptComponent" script="walk" speed="1"/>
</components></node></nodes></scene>)";
        const char* removed = R"(<scene name="Main"><nodes><node name="A"><components>
  <component type="ScriptComponent" script="hurt" power="1"/>
</components></node></nodes></scene>)";

        EXPECT_EQ(Patched(file, loaded, reordered), Text(R"(<scene name="Main"><nodes><node name="A"><components>
  <!-- hurts -->
  <component type="ScriptComponent" script="hurt" power="2"/>
  <!-- walks -->
  <component type="ScriptComponent" script="walk" speed="1"/>
</components></node></nodes></scene>)"));
        EXPECT_EQ(Patched(file, loaded, removed), Text(R"(<scene name="Main"><nodes><node name="A"><components>
  <!-- hurts -->
  <component type="ScriptComponent" script="hurt" power="1"/>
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

    TEST(SceneElementPatchTest, PatchElementsAreEditedAddedAndRemovedOneByOne) {
        const char* file = R"(
<components><component type="Canvas">
  <!-- title -->
  <patch-set visible="false" at-path="elements[name=Title]"/>
  <!-- dim -->
  <patch-remove at-path="elements[Dim]"/>
  <!-- plate -->
  <patch-set at-path="elements[Plate]" visible="false"/>
</component></components>
<!-- label -->
<patch-set at-path="children[Label]" layer="2"/>
<!-- old -->
<patch-remove at-path="children[Old]"/>)";
        const char* loaded = R"(<components><component type="Canvas">
<patch-remove at-path="elements[Dim]"/><patch-set at-path="elements[Title]" visible="false"/><patch-set at-path="elements[Plate]" visible="false"/>
</component></components><patch-remove at-path="children[Old]"/><patch-set at-path="children[Label]" layer="2"/>)";
        const char* current = R"(<components><component type="Canvas">
<patch-set at-path="elements[Title]" visible="false" x="3"/><patch-set at-path="elements[Plate]" visible="false"/><patch-set at-path="elements[Extra]" x="1"/>
</component></components><patch-remove at-path="children[Old]"/><patch-set at-path="children[Label]" layer="5"/><patch-add at-path="children[Mark]"><node name="Mark"/></patch-add>)";

        EXPECT_EQ(PatchedReference(file, loaded, current), ReferenceText(R"(
<components><component type="Canvas">
  <!-- title -->
  <patch-set visible="false" at-path="elements[name=Title]" x="3"/>
  <!-- plate -->
  <patch-set at-path="elements[Plate]" visible="false"/>
  <patch-set at-path="elements[Extra]" x="1"/>
</component></components>
<!-- label -->
<patch-set at-path="children[Label]" layer="5"/>
<!-- old -->
<patch-remove at-path="children[Old]"/>
<patch-add at-path="children[Mark]"><node name="Mark"/></patch-add>)"));
    }

    TEST(SceneElementPatchTest, AStalePatchStaysAndAFieldThatNoLongerDiffersLeavesItsPatchSet) {
        // Nothing is at Ghost, so the file loads without it; the two sets of Title are one in the normal form
        const char* file = R"(<components><component type="Canvas">
<patch-set at-path="elements[Ghost]" x="1"/><patch-set at-path="elements[Title]" x="1"/><patch-set at-path="elements[Title]" x="2" y="3"/>
</component></components><patch-set at-path="children[Ghost]" layer="1"/><patch-set at-path="children[Label]" layer="2"/>)";
        const char* loaded = R"(<components><component type="Canvas"><patch-set at-path="elements[Title]" x="2" y="3"/></component></components>
<patch-set at-path="children[Label]" layer="2"/>)";
        const char* current = R"(<components><component type="Canvas"><patch-set at-path="elements[Title]" y="3"/></component></components>)";

        EXPECT_EQ(PatchedReference(file, loaded, current), ReferenceText(R"(<components><component type="Canvas">
<patch-set at-path="elements[Ghost]" x="1"/><patch-set at-path="elements[Title]" y="3"/>
</component></components><patch-set at-path="children[Ghost]" layer="1"/>)"));
    }

    TEST(SceneElementPatchTest, AChangeTheFileSpellsAnotherWayReplacesWhatItSpellsItWith) {
        // A list written whole and a child's components set whole, both of which a normal form says with patches
        const char* file = R"(<components><component type="Canvas" visible="false"><elements><element name="A" x="1"/></elements></component></components>
<patch-set at-path="children[Label]"><components><component type="Text" text="a"/></components></patch-set><patch-set at-path="children[Other]" layer="1"/>)";
        const char* loaded = R"(<components><component type="Canvas" visible="false"><patch-set at-path="elements[A]" x="1"/></component></components>
<patch-set at-path="children[Label].components[type=Text]" text="a"/><patch-set at-path="children[Other]" layer="1"/>)";

        const char* untouched = R"(<components><component type="Canvas" visible="true"><patch-set at-path="elements[A]" x="1"/></component></components>
<patch-set at-path="children[Label].components[type=Text]" text="a"/><patch-set at-path="children[Other]" layer="1"/>)";
        EXPECT_EQ(PatchedReference(file, loaded, untouched),
                  ReferenceText(R"(<components><component type="Canvas" visible="true"><elements><element name="A" x="1"/></elements></component></components>
<patch-set at-path="children[Label]"><components><component type="Text" text="a"/></components></patch-set><patch-set at-path="children[Other]" layer="1"/>)"));

        const char* edited = R"(<components><component type="Canvas" visible="false"><patch-set at-path="elements[A]" x="2"/></component></components>
<patch-set at-path="children[Label].components[type=Text]" text="b"/><patch-set at-path="children[Other]" layer="1"/>)";
        EXPECT_EQ(PatchedReference(file, loaded, edited), ReferenceText(R"(<components><component type="Canvas" visible="false"><patch-set at-path="elements[A]" x="2"/></component></components>
<patch-set at-path="children[Other]" layer="1"/><patch-set at-path="children[Label].components[type=Text]" text="b"/>)"));
    }

    TEST(SceneElementPatchTest, ANewPatchAddStandsWhereTheCurrentFormAppliesIt) {
        const char* file = R"(
<!-- a -->
<patch-add at-path="children[A]" after="name=Kept"><node name="A"/></patch-add>
<!-- b -->
<patch-add at-path="children[B]" after="name=A"><node name="B"/></patch-add>)";
        const char* loaded = R"(<patch-add at-path="children[A]" after="name=Kept"><node name="A"/></patch-add><patch-add at-path="children[B]" after="name=A"><node name="B"/></patch-add>)";
        const char* current = R"(<patch-add at-path="children[N]" after="name=Kept"><node name="N"/></patch-add>
<patch-add at-path="children[A]" after="name=N"><node name="A"/></patch-add><patch-add at-path="children[B]" after="name=A"><node name="B"/></patch-add>)";

        EXPECT_EQ(PatchedReference(file, loaded, current), ReferenceText(R"(
<patch-add at-path="children[N]" after="name=Kept"><node name="N"/></patch-add>
<!-- a -->
<patch-add at-path="children[A]" after="name=N"><node name="A"/></patch-add>
<!-- b -->
<patch-add at-path="children[B]" after="name=A"><node name="B"/></patch-add>)"));

        // Without anchors the order of the elements is all there is
        const char* ends = R"(<patch-add at-path="children[A]"><node name="A"/></patch-add><patch-add at-path="children[B]"><node name="B"/></patch-add>)";
        const char* swapped = R"(<patch-add at-path="children[B]"><node name="B"/></patch-add><patch-add at-path="children[A]"><node name="A"/></patch-add>)";
        EXPECT_EQ(PatchedReference(ends, ends, swapped), ReferenceText(swapped));
    }

    TEST(SceneElementPatchTest, AnAddedItemIsEditedInsideItsPatchAndRemovedBeforeItComesBackAsAnotherType) {
        const char* file = R"(<patch-add at-path="children[X]"><node layer="1" name="X"><!-- kept --></node></patch-add>)";
        const char* loaded = R"(<patch-add at-path="children[X]"><node name="X" layer="1"/></patch-add>)";

        EXPECT_EQ(PatchedReference(file, loaded, R"(<patch-add at-path="children[X]"><node name="X" layer="2"/></patch-add>)"),
                  ReferenceText(R"(<patch-add at-path="children[X]"><node layer="2" name="X"><!-- kept --></node></patch-add>)"));

        const char* retyped = R"(<patch-remove at-path="children[X]"/><patch-add at-path="children[X]"><node type="Other" name="X"/></patch-add>)";
        EXPECT_EQ(PatchedReference(file, loaded, retyped), ReferenceText(retyped));
    }

    TEST(SceneElementPatchTest, AWriteIntoAnAddedItemGoesWithTheItemOrIsFoldedIntoIt) {
        const char* file = R"(<patch-add at-path="children[X]"><node name="X"/></patch-add><patch-set at-path="children[X]" layer="2"/>)";
        const char* loaded = R"(<patch-add at-path="children[X]"><node name="X" layer="2"/></patch-add>)";
        const char* edited = R"(<patch-add at-path="children[X]"><node name="X" layer="3"/></patch-add>)";

        EXPECT_EQ(PatchedReference(file, loaded, edited), ReferenceText(edited));
        EXPECT_EQ(PatchedReference(file, loaded, ""), ReferenceText(""));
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

    namespace {

        /// The text of the node @p file after the three-way patch from @p loaded to @p current; every reference of the file has the normal form @p reference
        String MergedNode(const char* file, const char* loaded, const char* current, const char* reference) {
            pugi::xml_document target;
            pugi::xml_document base;
            pugi::xml_document wanted;
            pugi::xml_document normal;
            Parse(target, file);
            Parse(base, loaded);
            Parse(wanted, current);
            Parse(normal, reference);
            PatchNodeElement(target.document_element(), wanted.document_element(), base.document_element(), [&normal](pugi::xml_node /*fileNode*/, pugi::xml_node out) {
                out.append_copy(normal.document_element());
                return true;
            });
            return XmlFieldDiff::CompactText(target.document_element());
        }

    }  // namespace

    TEST(SceneElementPatchTest, AThreeWayPatchEditsTheOverridesOfANestedReference) {
        // Another writer gave the reference a `y` and a comment since it was read
        const char* file = R"(<node name="F"><children><!-- kept --><node ref="nodes/Box"><components><component type="Transform" x="1" y="9"/></components></node></children></node>)";
        const char* reference = R"(<node ref="nodes/Box" name="Box"><components><component type="Transform" x="1"/></components></node>)";
        const char* loaded = R"(<node name="F"><children><node ref="nodes/Box" name="Box"><components><component type="Transform" x="1"/></components></node></children></node>)";
        const char* current =
            R"(<node name="F"><children><node ref="nodes/Box" name="Box"><components><component type="Transform" x="2"/></components><patch-set at-path="children[A]" layer="3"/></node></children></node>)";

        EXPECT_EQ(
            MergedNode(file, loaded, current, reference),
            Text(
                R"(<node name="F"><children><!-- kept --><node ref="nodes/Box"><components><component type="Transform" x="2" y="9"/></components><patch-set at-path="children[A]" layer="3"/></node></children></node>)"));

        // Written as another node, it takes the place of the reference
        const char* inlined = R"(<node name="F"><children><node name="Box"/></children></node>)";
        EXPECT_EQ(MergedNode(file, loaded, inlined, reference), Text(R"(<node name="F"><children><!-- kept --><node name="Box"/></children></node>)"));
    }

    namespace {

        /**
         * The text of the node @p file after PatchNodeElement from @p loaded to @p current. The file loads as @p loaded: the n-th node of the file, counted
         * with the nested ones, has the normal form of the n-th node of @p loaded, but for the root when @p rootLoadsAs is given.
         */
        String ExactNode(const char* file, const char* loaded, const char* current, const char* rootLoadsAs = nullptr) {
            pugi::xml_document target;
            pugi::xml_document base;
            pugi::xml_document wanted;
            Parse(target, file);
            Parse(base, loaded);
            Parse(wanted, current);
            pugi::xml_document rootForm;
            if (rootLoadsAs) {
                Parse(rootForm, rootLoadsAs);
            }
            const auto collect = [](pugi::xml_node root) {
                Vector<pugi::xml_node> nodes{root};
                CollectNodes(root.child("children"), nodes);
                return nodes;
            };
            const Vector<pugi::xml_node> fileNodes = collect(target.document_element());
            const Vector<pugi::xml_node> loadedNodes = collect(base.document_element());
            EXPECT_EQ(fileNodes.size(), loadedNodes.size());

            PatchNodeElement(target.document_element(), wanted.document_element(), base.document_element(), [&](pugi::xml_node fileNode, pugi::xml_node out) {
                const auto found = eastl::find(fileNodes.begin(), fileNodes.end(), fileNode);
                if (found == fileNodes.end()) {
                    ADD_FAILURE() << "asked for a node that is not one of the file";
                    return false;
                }
                out.append_copy(rootLoadsAs && found == fileNodes.begin() ? rootForm.document_element() : loadedNodes[static_cast<size_t>(found - fileNodes.begin())]);
                return true;
            });
            return XmlFieldDiff::CompactText(target.document_element());
        }

        constexpr const char* kShapeFile = R"(<node name="F" layer="2">
  <components>
    <!-- where it is -->
    <component type="Transform" y="0" x="1"/>
    <!-- how it looks -->
    <component type="Quad" blend="Alpha"/>
    <component type="Text"/>
  </components>
  <children>
    <!-- the first -->
    <node name="A"><components><component type="Quad"/></components></node>
    <node ref="nodes/Box" name="B"/>
    <!-- the last -->
    <node name="C"/>
  </children>
</node>)";

        constexpr const char* kShapeLoaded = R"(<node name="F" layer="2"><components>
  <component type="Transform" x="1"/><component type="Quad" blend="Alpha"/><component type="Text"/>
</components><children>
  <node name="A"><components><component type="Quad"/></components></node><node ref="nodes/Box" name="B"/><node name="C"/>
</children></node>)";

    }  // namespace

    TEST(SceneElementPatchTest, ANodeThatLoadsAsItsBaseTakesARemovedComponentWithTheCommentAboveIt) {
        const char* current = R"(<node name="F" layer="2"><components>
  <component type="Transform" x="1"/><component type="Text"/>
</components><children>
  <node name="A"><components><component type="Quad"/></components></node><node ref="nodes/Box" name="B"/><node name="C"/>
</children></node>)";

        EXPECT_EQ(ExactNode(kShapeFile, kShapeLoaded, current), Text(R"(<node name="F" layer="2">
  <components>
    <!-- where it is -->
    <component type="Transform" y="0" x="1"/>
    <component type="Text"/>
  </components>
  <children>
    <!-- the first -->
    <node name="A"><components><component type="Quad"/></components></node>
    <node ref="nodes/Box" name="B"/>
    <!-- the last -->
    <node name="C"/>
  </children>
</node>)"));
    }

    TEST(SceneElementPatchTest, ANodeThatLoadsAsItsBaseTakesAComponentInsertedBeforeAnotherAtItsPlace) {
        const char* current = R"(<node name="F" layer="2"><components>
  <component type="Transform" x="1"/><component type="Clip"/><component type="Quad" blend="Alpha"/><component type="Text"/>
</components><children>
  <node name="A"><components><component type="Quad"/></components></node><node ref="nodes/Box" name="B"/><node name="C"/>
</children></node>)";

        EXPECT_EQ(ExactNode(kShapeFile, kShapeLoaded, current), Text(R"(<node name="F" layer="2">
  <components>
    <!-- where it is -->
    <component type="Transform" y="0" x="1"/>
    <component type="Clip"/>
    <!-- how it looks -->
    <component type="Quad" blend="Alpha"/>
    <component type="Text"/>
  </components>
  <children>
    <!-- the first -->
    <node name="A"><components><component type="Quad"/></components></node>
    <node ref="nodes/Box" name="B"/>
    <!-- the last -->
    <node name="C"/>
  </children>
</node>)"));
    }

    TEST(SceneElementPatchTest, ANodeThatLoadsAsItsBaseTakesARemovedChildAndAnInstanceAmongThemWithTheirComments) {
        const char* current = R"(<node name="F" layer="2"><components>
  <component type="Transform" x="1"/><component type="Quad" blend="Alpha"/><component type="Text"/>
</components><children><node ref="nodes/Box" name="B"/></children></node>)";

        EXPECT_EQ(ExactNode(kShapeFile, kShapeLoaded, current), Text(R"(<node name="F" layer="2">
  <components>
    <!-- where it is -->
    <component type="Transform" y="0" x="1"/>
    <!-- how it looks -->
    <component type="Quad" blend="Alpha"/>
    <component type="Text"/>
  </components>
  <children>
    <node ref="nodes/Box" name="B"/>
  </children>
</node>)"));

        // A reference below goes the same way
        const char* withoutInstance = R"(<node name="F" layer="2"><components>
  <component type="Transform" x="1"/><component type="Quad" blend="Alpha"/><component type="Text"/>
</components><children><node name="A"><components><component type="Quad"/></components></node><node name="C"/></children></node>)";
        EXPECT_EQ(ExactNode(kShapeFile, kShapeLoaded, withoutInstance), Text(R"(<node name="F" layer="2">
  <components>
    <!-- where it is -->
    <component type="Transform" y="0" x="1"/>
    <!-- how it looks -->
    <component type="Quad" blend="Alpha"/>
    <component type="Text"/>
  </components>
  <children>
    <!-- the first -->
    <node name="A"><components><component type="Quad"/></components></node>
    <!-- the last -->
    <node name="C"/>
  </children>
</node>)"));
    }

    TEST(SceneElementPatchTest, ANodeThatLoadsAsItsBaseTakesAMovedChildAndKeepsTheComments) {
        const char* current = R"(<node name="F" layer="2"><components>
  <component type="Transform" x="1"/><component type="Quad" blend="Alpha"/><component type="Text"/>
</components><children>
  <node name="C"/><node name="A"><components><component type="Quad"/></components></node><node ref="nodes/Box" name="B"/>
</children></node>)";

        EXPECT_EQ(ExactNode(kShapeFile, kShapeLoaded, current), Text(R"(<node name="F" layer="2">
  <components>
    <!-- where it is -->
    <component type="Transform" y="0" x="1"/>
    <!-- how it looks -->
    <component type="Quad" blend="Alpha"/>
    <component type="Text"/>
  </components>
  <children>
    <!-- the last -->
    <node name="C"/>
    <!-- the first -->
    <node name="A"><components><component type="Quad"/></components></node>
    <node ref="nodes/Box" name="B"/>
  </children>
</node>)"));
    }

    TEST(SceneElementPatchTest, ANodeThatChangedUnderTheEditsIsMergedAndNothingOfItIsRemoved) {
        // The file holds a component that the base does not: the file is not what the base was read from
        const char* changedFile = R"(<node name="F"><components><component type="Transform" x="1"/><component type="Extra"/></components></node>)";
        const char* loaded = R"(<node name="F"><components><component type="Transform" x="1"/></components></node>)";
        const char* current = R"(<node name="F"><components><component type="Transform" x="2"/></components></node>)";

        EXPECT_EQ(ExactNode(changedFile, loaded, current, changedFile), Text(R"(<node name="F"><components><component type="Transform" x="2"/><component type="Extra"/></components></node>)"));
    }

    TEST(SceneElementPatchTest, AMergeWritesAScriptIntoTheElementOfItsFile) {
        // Another writer put a script ahead of the two the base was read with
        const char* changedFile = R"(<node name="F"><components>
  <component type="ScriptComponent" script="new"/><component type="ScriptComponent" script="walk"/><component type="ScriptComponent" script="hurt"/>
</components></node>)";
        const char* loaded = R"(<node name="F"><components><component type="ScriptComponent" script="walk"/><component type="ScriptComponent" script="hurt"/></components></node>)";
        const char* current = R"(<node name="F"><components><component type="ScriptComponent" script="walk"/><component type="ScriptComponent" script="hurt" power="2"/></components></node>)";

        EXPECT_EQ(ExactNode(changedFile, loaded, current, changedFile), Text(R"(<node name="F"><components>
  <component type="ScriptComponent" script="new"/><component type="ScriptComponent" script="walk"/><component type="ScriptComponent" script="hurt" power="2"/>
</components></node>)"));
    }

    namespace {

        // Another writer gave the root a layer since the three children were read
        constexpr const char* kChildrenFile = R"(<node name="F" layer="5"><children><node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/></children></node>)";
        constexpr const char* kChildrenLoaded = R"(<node name="F"><children><node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/></children></node>)";

        /// kChildrenFile after the three-way patch to a root whose children are @p children
        String MergedChildren(const char* children) {
            const String current = "<node name=\"F\"><children>{}</children></node>"_format(children);
            return ExactNode(kChildrenFile, kChildrenLoaded, current.c_str(), kChildrenFile);
        }

    }  // namespace

    TEST(SceneElementPatchTest, AMergeWritesNoChildOverAnotherWhenOneWasRemoved) {
        EXPECT_EQ(MergedChildren(R"(<node name="B" layer="20"/><node name="C" layer="3"/>)"),
                  Text(R"(<node name="F" layer="5"><children><node name="A" layer="1"/><node name="B" layer="20"/><node name="C" layer="3"/></children></node>)"));
    }

    TEST(SceneElementPatchTest, AMergeWritesNoChildOverAnotherWhenOneWasInserted) {
        EXPECT_EQ(MergedChildren(R"(<node name="N" layer="9"/><node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/>)"),
                  Text(R"(<node name="F" layer="5"><children><node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/><node name="N" layer="9"/></children></node>)"));
    }

    TEST(SceneElementPatchTest, AMergeWritesNoChildOverAnotherWhenOneWasMoved) {
        EXPECT_EQ(MergedChildren(R"(<node name="C" layer="30"/><node name="A" layer="1"/><node name="B" layer="2"/>)"),
                  Text(R"(<node name="F" layer="5"><children><node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="30"/></children></node>)"));
    }

    TEST(SceneElementPatchTest, AMergeTellsAReferenceWrittenInlineByItsName) {
        // R has the shape of the inline Box, which must take the place of the reference it was and not the element of R
        const char* changedFile = R"(<node name="F" layer="5"><children><node ref="nodes/Box" name="Box"/><node name="R"><components><component type="Quad"/></components></node></children></node>)";
        const char* loaded = R"(<node name="F"><children><node ref="nodes/Box" name="Box"/><node name="R"><components><component type="Quad"/></components></node></children></node>)";
        const char* current = R"(<node name="F"><children><node name="Box"><components><component type="Quad"/></components></node></children></node>)";

        EXPECT_EQ(
            ExactNode(changedFile, loaded, current, changedFile),
            Text(
                R"(<node name="F" layer="5"><children><node name="Box"><components><component type="Quad"/></components></node><node name="R"><components><component type="Quad"/></components></node></children></node>)"));
    }

    namespace {

        /// A `<node>` with @p attributes whose list @p list holds @p items
        String NodeWith(const char* attributes, const char* list, const char* items) {
            return "<node name=\"F\"{}><{}>{}</{}></node>"_format(attributes, list, items, list);
        }

        /**
         * The text of a node after the three-way patch of its list @p list: the file holds @p file, to which another writer also gave the root a
         * layer, and it was read as @p loaded. Every node of the file is written as it loads.
         */
        String MergedList(const char* list, const char* file, const char* loaded, const char* current) {
            pugi::xml_document target;
            pugi::xml_document base;
            pugi::xml_document wanted;
            Parse(target, NodeWith(" layer=\"5\"", list, file).c_str());
            Parse(base, NodeWith("", list, loaded).c_str());
            Parse(wanted, NodeWith("", list, current).c_str());
            PatchNodeElement(target.document_element(), wanted.document_element(), base.document_element(), [](pugi::xml_node fileNode, pugi::xml_node out) {
                out.append_copy(fileNode);
                return true;
            });
            return XmlFieldDiff::CompactText(target.document_element());
        }

        String MergedListText(const char* list, const char* items) {
            return Text(NodeWith(" layer=\"5\"", list, items).c_str());
        }

        // Three children of one name
        constexpr const char* kNamesakes = R"(<node name="X" layer="1"/><node name="X" layer="2"/><node name="X" layer="3"/>)";

        // Three scripts of one file
        constexpr const char* kScripts =
            R"(<component type="ScriptComponent" script="a" power="1"/><component type="ScriptComponent" script="a" power="2"/><component type="ScriptComponent" script="a" power="3"/>)";

    }  // namespace

    TEST(SceneElementPatchTest, AMergeEditsOneOfNamesakesWhereItIs) {
        const char* current = R"(<node name="X" layer="1"/><node name="X" layer="20"/><node name="X" layer="3"/>)";
        EXPECT_EQ(MergedList("children", kNamesakes, kNamesakes, current), MergedListText("children", current));

        // Namesakes of one text: the other writer changed the second, the first is edited here
        const char* twins = R"(<node name="X" layer="1"/><node name="X" layer="1"/>)";
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="1"/><node name="X" layer="7"/>)", twins, R"(<node name="X" layer="9"/><node name="X" layer="1"/>)"),
                  MergedListText("children", R"(<node name="X" layer="9"/><node name="X" layer="7"/>)"));
    }

    TEST(SceneElementPatchTest, AMergeAddsAnEditedNamesakeThatItCannotTellFromTheRest) {
        // The first one was removed, so the edited one may be either of the two that changed
        EXPECT_EQ(MergedList("children", kNamesakes, kNamesakes, R"(<node name="X" layer="20"/><node name="X" layer="3"/>)"),
                  MergedListText("children", R"(<node name="X" layer="1"/><node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="20"/>)"));

        // A new node of the same shape does not even out the counts for a weaker match
        EXPECT_EQ(MergedList("children", kNamesakes, kNamesakes, R"(<node name="X" layer="20"/><node name="X" layer="3"/><node name="N" layer="9"/>)"),
                  MergedListText("children", R"(<node name="X" layer="1"/><node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="20"/><node name="N" layer="9"/>)"));

        // Each took the value of the next: no element of a node that is gone is written over
        EXPECT_EQ(MergedList("children", kNamesakes, kNamesakes, R"(<node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="4"/>)"),
                  MergedListText("children", R"(<node name="X" layer="1"/><node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="4"/>)"));

        // The other writer removed one and changed another, so the edited first one has no element that is surely its own
        const char* file = R"(<node name="X" layer="22"/><node name="X" layer="3"/>)";
        EXPECT_EQ(MergedList("children", file, kNamesakes, R"(<node name="X" layer="10"/><node name="X" layer="2"/><node name="X" layer="3"/>)"),
                  MergedListText("children", R"(<node name="X" layer="22"/><node name="X" layer="3"/><node name="X" layer="10"/>)"));
    }

    TEST(SceneElementPatchTest, AMergeGivesNoElementOfARemovedChildToARenamedOne) {
        const char* loaded = R"(<node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/>)";

        EXPECT_EQ(MergedList("children", loaded, loaded, R"(<node name="B2" layer="2"/><node name="C" layer="3"/>)"),
                  MergedListText("children", R"(<node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/><node name="B2" layer="2"/>)"));

        // A node inserted and another renamed, the other writer's change on the renamed one
        const char* file = R"(<node name="A" layer="1" active="false"/><node name="B" layer="2"/><node name="C" layer="3"/>)";
        EXPECT_EQ(MergedList("children", file, loaded, R"(<node name="N" layer="9"/><node name="A2" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/>)"),
                  MergedListText("children", R"(<node name="A" layer="1" active="false"/><node name="B" layer="2"/><node name="C" layer="3"/><node name="N" layer="9"/><node name="A2" layer="1"/>)"));
    }

    TEST(SceneElementPatchTest, AMergeWritesNoScriptOverAnotherOfItsFile) {
        const char* edited =
            R"(<component type="ScriptComponent" script="a" power="1"/><component type="ScriptComponent" script="a" power="20"/><component type="ScriptComponent" script="a" power="3"/>)";
        EXPECT_EQ(MergedList("components", kScripts, kScripts, edited), MergedListText("components", edited));

        const char* withoutFirst = R"(<component type="ScriptComponent" script="a" power="20"/><component type="ScriptComponent" script="a" power="3"/>)";
        EXPECT_EQ(
            MergedList("components", kScripts, kScripts, withoutFirst),
            MergedListText(
                "components",
                R"(<component type="ScriptComponent" script="a" power="1"/><component type="ScriptComponent" script="a" power="2"/><component type="ScriptComponent" script="a" power="3"/><component type="ScriptComponent" script="a" power="20"/>)"));

        // The other writer removed the first and changed the second
        const char* file = R"(<component type="ScriptComponent" script="a" power="22"/><component type="ScriptComponent" script="a" power="3"/>)";
        const char* current =
            R"(<component type="ScriptComponent" script="a" power="10"/><component type="ScriptComponent" script="a" power="2"/><component type="ScriptComponent" script="a" power="3"/>)";
        EXPECT_EQ(MergedList("components", file, kScripts, current),
                  MergedListText(
                      "components",
                      R"(<component type="ScriptComponent" script="a" power="22"/><component type="ScriptComponent" script="a" power="3"/><component type="ScriptComponent" script="a" power="10"/>)"));
    }

    TEST(SceneElementPatchTest, AMergeGuessesNoPlaceWhenAnAdditionEvensOutARemoval) {
        // The other writer removed the first, changed the second and added one: as many as before, and one of them still stands at a free place
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="22"/><node name="X" layer="3"/><node name="X" layer="9"/>)", kNamesakes,
                             R"(<node name="X" layer="10"/><node name="X" layer="2"/><node name="X" layer="3"/>)"),
                  MergedListText("children", R"(<node name="X" layer="22"/><node name="X" layer="3"/><node name="X" layer="9"/><node name="X" layer="10"/>)"));

        // The same done here, and the other writer changed the first
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="11"/><node name="X" layer="2"/><node name="X" layer="3"/>)", kNamesakes,
                             R"(<node name="X" layer="20"/><node name="X" layer="3"/><node name="X" layer="9"/>)"),
                  MergedListText("children", R"(<node name="X" layer="11"/><node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="20"/><node name="X" layer="9"/>)"));

        // Nodes of one shape under other names
        const char* distinct = R"(<node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/>)";
        EXPECT_EQ(MergedList("children", distinct, distinct, R"(<node name="B2" layer="2"/><node name="C" layer="3"/><node name="N" layer="9"/>)"),
                  MergedListText("children", R"(<node name="A" layer="1"/><node name="B" layer="2"/><node name="C" layer="3"/><node name="B2" layer="2"/><node name="N" layer="9"/>)"));

        const char* scripts =
            R"(<component type="ScriptComponent" script="a" power="22"/><component type="ScriptComponent" script="a" power="3"/><component type="ScriptComponent" script="a" power="9"/>)";
        const char* current =
            R"(<component type="ScriptComponent" script="a" power="10"/><component type="ScriptComponent" script="a" power="2"/><component type="ScriptComponent" script="a" power="3"/>)";
        EXPECT_EQ(
            MergedList("components", scripts, kScripts, current),
            MergedListText(
                "components",
                R"(<component type="ScriptComponent" script="a" power="22"/><component type="ScriptComponent" script="a" power="3"/><component type="ScriptComponent" script="a" power="9"/><component type="ScriptComponent" script="a" power="10"/>)"));
    }

    TEST(SceneElementPatchTest, AMergeKeepsTheChangeOfANamesakeWhenASiblingIsAddedRemovedOrMovedHere) {
        const char* firstChanged = R"(<node name="X" layer="11"/><node name="X" layer="2"/><node name="X" layer="3"/>)";

        // Added: one in front, and the first edited
        EXPECT_EQ(MergedList("children", firstChanged, kNamesakes, R"(<node name="X" layer="9"/><node name="X" layer="10"/><node name="X" layer="2"/><node name="X" layer="3"/>)"),
                  MergedListText("children", R"(<node name="X" layer="11"/><node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="9"/><node name="X" layer="10"/>)"));

        // Removed: the first, and the second edited
        EXPECT_EQ(MergedList("children", firstChanged, kNamesakes, R"(<node name="X" layer="20"/><node name="X" layer="3"/>)"),
                  MergedListText("children", R"(<node name="X" layer="11"/><node name="X" layer="2"/><node name="X" layer="3"/><node name="X" layer="20"/>)"));

        // Moved: the last to the front, and the other two edited
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="1"/><node name="X" layer="22"/><node name="X" layer="3"/>)", kNamesakes,
                             R"(<node name="X" layer="3"/><node name="X" layer="10"/><node name="X" layer="20"/>)"),
                  MergedListText("children", R"(<node name="X" layer="1"/><node name="X" layer="22"/><node name="X" layer="3"/><node name="X" layer="10"/><node name="X" layer="20"/>)"));
    }

    TEST(SceneElementPatchTest, AMergeKeepsTheChangeOfANamesakeWhenTheOtherWriterAddedRemovedOrMovedASibling) {
        const char* secondEdited = R"(<node name="X" layer="1"/><node name="X" layer="20"/><node name="X" layer="3"/>)";

        // Added: one in front, and the second changed
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="9"/><node name="X" layer="1"/><node name="X" layer="22"/><node name="X" layer="3"/>)", kNamesakes, secondEdited),
                  MergedListText("children", R"(<node name="X" layer="9"/><node name="X" layer="1"/><node name="X" layer="22"/><node name="X" layer="3"/><node name="X" layer="20"/>)"));

        // Removed: the first, and the last changed
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="2"/><node name="X" layer="33"/>)", kNamesakes, R"(<node name="X" layer="10"/><node name="X" layer="2"/><node name="X" layer="3"/>)"),
                  MergedListText("children", R"(<node name="X" layer="2"/><node name="X" layer="33"/><node name="X" layer="10"/>)"));

        // Moved: the last to the front, and the other two changed
        EXPECT_EQ(MergedList("children", R"(<node name="X" layer="3"/><node name="X" layer="11"/><node name="X" layer="22"/>)", kNamesakes, secondEdited),
                  MergedListText("children", R"(<node name="X" layer="3"/><node name="X" layer="11"/><node name="X" layer="22"/><node name="X" layer="20"/>)"));
    }

    namespace {

        constexpr const char* kQuad = R"(<component type="Quad"/>)";
        constexpr const char* kText = R"(<component type="Text"/>)";
        constexpr const char* kButton = R"(<component type="Button"/>)";
        constexpr const char* kShadowedQuad = R"(<component type="Quad"/><component type="Shadow"/>)";

        /// A child that only its components tell from its namesakes
        String Shaped(int layer, const char* components) {
            return "<node name=\"X\" layer=\"{}\"><components>{}</components></node>"_format(layer, components);
        }

        String Children(const String& first, const String& second) {
            return "{}{}"_format(first, second);
        }

    }  // namespace

    TEST(SceneElementPatchTest, AMergePairsNoNamesakeByPlaceWithOtherComponentsWhenItsOwnAreThereElsewhere) {
        const String loaded = Children(Shaped(1, kQuad), Shaped(2, kText));

        // The other writer swapped the two and edited both
        const String swapped = Children(Shaped(22, kText), Shaped(11, kQuad));
        EXPECT_EQ(MergedList("children", swapped.c_str(), loaded.c_str(), Children(Shaped(10, kQuad), Shaped(2, kText)).c_str()),
                  MergedListText("children", Children(swapped, Shaped(10, kQuad)).c_str()));

        // Here the Text node took the first place and a new one the second
        const String edited = Children(Shaped(11, kQuad), Shaped(2, kText));
        const String current = Children(Shaped(20, kText), Shaped(9, kButton));
        EXPECT_EQ(MergedList("children", edited.c_str(), loaded.c_str(), current.c_str()), MergedListText("children", Children(edited, current).c_str()));
    }

    TEST(SceneElementPatchTest, AMergePatchesANamesakeThatGainedAComponentWhereItIs) {
        const String loaded = Children(Shaped(1, kQuad), Shaped(2, kText));
        const String file = Children(Shaped(1, kQuad), Shaped(22, kText));
        const String current = Children(Shaped(1, kShadowedQuad), Shaped(2, kText));

        EXPECT_EQ(MergedList("children", file.c_str(), loaded.c_str(), current.c_str()), MergedListText("children", Children(Shaped(1, kShadowedQuad), Shaped(22, kText)).c_str()));
    }

    namespace {

        /// How many texts of elements a patch of a scene of @p count sibling nodes makes when every node of it changed
        size_t TextsToPatch(size_t count) {
            String loaded = "<scene name=\"Main\"><nodes>";
            String current = loaded;
            for (size_t i = 0; i < count; ++i) {
                loaded += "<node name=\"{}\" layer=\"1\"/>"_format(i);
                current += "<node name=\"{}\" layer=\"2\"/>"_format(i);
            }
            loaded += "</nodes></scene>";
            current += "</nodes></scene>";

            const size_t before = XmlFieldDiff::CompactTextCount();
            Patched(loaded.c_str(), loaded.c_str(), current.c_str());
            return XmlFieldDiff::CompactTextCount() - before;
        }

    }  // namespace

    TEST(SceneElementPatchTest, TheTextsAPatchMakesGrowWithTheSiblingsAndNotWithTheirPairs) {
        // A text per pair of siblings would make about four times as many for twice the nodes
        EXPECT_LT(TextsToPatch(128), 3 * TextsToPatch(64));
    }

    TEST(SceneElementPatchTest, AMergeHoldsOnceAChildThatBothWritersAdded) {
        const char* loaded = R"(<node name="A"/>)";
        const char* file = R"(<node name="A"/><node name="N" layer="2"/>)";

        EXPECT_EQ(MergedList("children", file, loaded, file), MergedListText("children", file));

        // The one of the file answers for one of the two added here
        const char* twice = R"(<node name="A"/><node name="N" layer="2"/><node name="N" layer="2"/>)";
        EXPECT_EQ(MergedList("children", file, loaded, twice), MergedListText("children", twice));

        // One that was read already is not an addition of the other writer
        EXPECT_EQ(MergedList("children", file, file, twice), MergedListText("children", twice));
    }

    TEST(SceneElementPatchTest, AMergeAddsNoSecondComponentBesideTheOneTheFileGot) {
        const char* loaded = R"(<component type="Transform" x="1"/>)";

        // A type a node holds once: the file's element takes what was written here
        const char* file = R"(<component type="Transform" x="1"/><component type="Quad" blend="Additive"/>)";
        const char* current = R"(<component type="Transform" x="1"/><component type="Quad" width="4"/>)";
        EXPECT_EQ(MergedList("components", file, loaded, current), MergedListText("components", R"(<component type="Transform" x="1"/><component type="Quad" blend="Additive" width="4"/>)"));

        // Several of a type: the same one is not added again, and it answers for one addition only
        const char* scripted = R"(<component type="Transform" x="1"/><component type="ScriptComponent" script="a"/>)";
        EXPECT_EQ(MergedList("components", scripted, loaded, scripted), MergedListText("components", scripted));
        const char* twice = R"(<component type="Transform" x="1"/><component type="ScriptComponent" script="a"/><component type="ScriptComponent" script="a"/>)";
        EXPECT_EQ(MergedList("components", scripted, loaded, twice), MergedListText("components", twice));
    }

}  // namespace BECore::Tests
