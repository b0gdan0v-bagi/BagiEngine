// The splices into the normal form of a node of a node file (Scene/NodeFileStructure): what each makes and what it refuses.

#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileStructure.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIImageComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // What a save writes for the node: components first, children last, only what differs from the defaults
        constexpr const char* kForm = R"(<node name="F"><components><component type="TransformComponent" x="1"/><component type="RectComponent" width="30" height="40"/></components><children>
  <node name="A"/><node name="B"/><node name="A" layer="3"/></children></node>)";

        constexpr const char* kLeafForm = R"(<node name="Leaf"/>)";

        bool NoFile(StringView /*ref*/, pugi::xml_document& /*out*/, String& error) {
            error = "no node files in this test";
            return false;
        }

        class NodeFileStructureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ASSERT_TRUE(_form.load_string(kForm));
            }

            pugi::xml_node Node() {
                return _form.document_element();
            }

            String Text() {
                return XmlFieldDiff::CompactText(Node());
            }

            static String Text(const char* xml) {
                pugi::xml_document document;
                EXPECT_TRUE(document.load_string(xml));
                return XmlFieldDiff::CompactText(document.document_element());
            }

            /// The node the XML says, as a load makes it
            static IntrusivePtr<SceneNode> Live(const char* xml) {
                pugi::xml_document document;
                EXPECT_TRUE(document.load_string(xml));
                return DeserializeNode(document.document_element(), "NodeFileStructureTest");
            }

            pugi::xml_document _form;
        };

    }  // namespace

    TEST_F(NodeFileStructureTest, AComponentIsInsertedAtItsPlaceAndWithoutItsDefaults) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="Live"><components><component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4"/></component></components></node>)");
        const IComponent& quad = *live->GetComponents().front();

        ASSERT_TRUE(InsertComponent(Node(), quad, 1));
        EXPECT_EQ(Text(), Text(R"(<node name="F"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4"/></component>
            <component type="RectComponent" width="30" height="40"/></components><children><node name="A"/><node name="B"/><node name="A" layer="3"/></children></node>)"));

        const std::expected<void, String> again = InsertComponent(Node(), quad, 0);
        ASSERT_FALSE(again);
        EXPECT_NE(again.error().find("QuadRendererComponent"), String::npos);
    }

    TEST_F(NodeFileStructureTest, AComponentGoesFrontEndAndPastTheEndOfAnEmptyNode) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="Live"><components><component type="ClickableComponent"/></components></node>)");
        const IComponent& clickable = *live->GetComponents().front();

        ASSERT_TRUE(InsertComponent(Node(), clickable, 99));
        const pugi::xml_node components = Node().child("components");
        EXPECT_STREQ(components.first_child().attribute("type").value(), "TransformComponent");
        EXPECT_STREQ(components.last_child().attribute("type").value(), "ClickableComponent");

        // A node with children and no components gets `<components>` ahead of them, the place a save writes it
        pugi::xml_document bare;
        ASSERT_TRUE(bare.load_string(R"(<node name="Bare"><children><node name="A"/></children></node>)"));
        ASSERT_TRUE(InsertComponent(bare.document_element(), clickable, 0));
        EXPECT_STREQ(bare.document_element().first_child().name(), "components");
        EXPECT_STREQ(bare.document_element().last_child().name(), "children");
    }

    TEST_F(NodeFileStructureTest, ARemovedComponentTakesItsListWhenItWasTheLast) {
        ASSERT_TRUE(RemoveComponent(Node(), "RectComponent", 0));
        EXPECT_EQ(Node().child("components").select_nodes("component").size(), 1U);
        ASSERT_TRUE(RemoveComponent(Node(), "TransformComponent", 0));
        EXPECT_FALSE(Node().child("components"));
        EXPECT_TRUE(Node().child("children"));

        const std::expected<void, String> missing = RemoveComponent(Node(), "TransformComponent", 0);
        ASSERT_FALSE(missing);
        EXPECT_NE(missing.error().find("TransformComponent"), String::npos);
    }

    TEST_F(NodeFileStructureTest, AReplacedComponentKeepsItsPlace) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="Live"><components><component type="TransformComponent" x="9"/></components></node>)");

        ASSERT_TRUE(ReplaceComponent(Node(), *live->GetComponents().front(), 0));
        EXPECT_EQ(Text(), Text(R"(<node name="F"><components><component type="TransformComponent" x="9"/><component type="RectComponent" width="30" height="40"/></components>
            <children><node name="A"/><node name="B"/><node name="A" layer="3"/></children></node>)"));

        const IntrusivePtr<SceneNode> other = Live(R"(<node name="Live"><components><component type="ClickableComponent"/></components></node>)");
        EXPECT_FALSE(ReplaceComponent(Node(), *other->GetComponents().front(), 0));
    }

    TEST_F(NodeFileStructureTest, AComponentOfAClassThatAllowsSeveralIsAddedAndChosenByItsOrdinal) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="Live"><components><component type="ScriptComponent" script="a"/><component type="ScriptComponent" script="b"/></components></node>)");
        pugi::xml_document bare;
        ASSERT_TRUE(bare.load_string(R"(<node name="F"/>)"));
        const pugi::xml_node node = bare.document_element();

        ASSERT_TRUE(InsertComponent(node, *live->GetComponents()[0], 0));
        ASSERT_TRUE(InsertComponent(node, *live->GetComponents()[1], 1));
        const IntrusivePtr<SceneNode> other = Live(R"(<node name="Live"><components><component type="ScriptComponent" script="c"/></components></node>)");
        ASSERT_TRUE(ReplaceComponent(node, *other->GetComponents().front(), 1));
        EXPECT_EQ(XmlFieldDiff::CompactText(node),
                  Text(R"(<node name="F"><components><component type="ScriptComponent" script="a"/><component type="ScriptComponent" script="c"/></components></node>)"));

        EXPECT_FALSE(RemoveComponent(node, "ScriptComponent", 2));
        ASSERT_TRUE(RemoveComponent(node, "ScriptComponent", 1));
        EXPECT_EQ(XmlFieldDiff::CompactText(node), Text(R"(<node name="F"><components><component type="ScriptComponent" script="a"/></components></node>)"));
    }

    TEST_F(NodeFileStructureTest, AChildIsInsertedAtItsPlaceWithItsOwnSubtree) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="N" layer="2"><components><component type="TransformComponent" x="5"/></components><children><node name="Sub"/></children></node>)");

        ASSERT_TRUE(InsertChild(Node(), *live, 1, &NoFile, {}));
        EXPECT_EQ(Text(), Text(R"(<node name="F"><components><component type="TransformComponent" x="1"/><component type="RectComponent" width="30" height="40"/></components><children>
            <node name="A"/><node name="N" layer="2"><components><component type="TransformComponent" x="5"/></components><children><node name="Sub"/></children></node>
            <node name="B"/><node name="A" layer="3"/></children></node>)"));
    }

    TEST_F(NodeFileStructureTest, AFirstChildMakesTheListAfterTheComponents) {
        pugi::xml_document bare;
        ASSERT_TRUE(bare.load_string(R"(<node name="Bare"><components><component type="TransformComponent"/></components></node>)"));
        const IntrusivePtr<SceneNode> live = Live(kLeafForm);

        ASSERT_TRUE(InsertChild(bare.document_element(), *live, 0, &NoFile, {}));
        EXPECT_STREQ(bare.document_element().last_child().name(), "children");
        EXPECT_STREQ(bare.document_element().last_child().first_child().attribute("name").value(), "Leaf");
    }

    TEST_F(NodeFileStructureTest, ARemovedChildIsTheNthOfItsNameAndTakesItsListWhenItWasTheLast) {
        ASSERT_TRUE(RemoveChild(Node(), "A", 1));
        EXPECT_EQ(Text(), Text(R"(<node name="F"><components><component type="TransformComponent" x="1"/><component type="RectComponent" width="30" height="40"/></components>
            <children><node name="A"/><node name="B"/></children></node>)"));

        const std::expected<void, String> past = RemoveChild(Node(), "A", 1);
        ASSERT_FALSE(past);
        EXPECT_NE(past.error().find("'A'"), String::npos);

        ASSERT_TRUE(RemoveChild(Node(), "A", 0));
        ASSERT_TRUE(RemoveChild(Node(), "B", 0));
        EXPECT_FALSE(Node().child("children"));
    }

    TEST_F(NodeFileStructureTest, ThePlaceOfAComponentIsBehindTheNearestEarlierOneThatTheFileHas) {
        const IntrusivePtr<SceneNode> live = Live(
            R"(<node name="Live"><components><component type="ClickableComponent"/><component type="TransformComponent"/><component type="QuadRendererComponent"/><component type="RectComponent"/></components></node>)");
        const auto& components = live->GetComponents();

        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *components[0]), 0U);  // nothing before it
        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *components[2]), 1U);  // behind the transform
        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *components[3]), 1U);  // the quad is not in the file: behind the transform too

        // Asked again after an item before it was written
        const IntrusivePtr<SceneNode> quad = Live(R"(<node name="Q"><components><component type="QuadRendererComponent"/></components></node>)");
        ASSERT_TRUE(InsertComponent(Node(), *quad->GetComponents().front(), 1));
        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *components[3]), 2U);
    }

    TEST_F(NodeFileStructureTest, ThePlaceOfAChildPairsTheChildrenOfOneNameInOrder) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="Live"><children><node name="New"/><node name="A"/><node name="A" layer="3"/><node name="Fresh"/></children></node>)");
        const auto& children = live->GetChildren();

        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *children[0]), 0U);
        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *children[2]), 1U);  // the second A of the live list follows the first A of the file
        EXPECT_EQ(PlaceAfterPartner(Node(), *live, *children[3]), 3U);  // behind the second A of the file
    }

    namespace {

        constexpr const char* kCanvasNode = R"(<node name="Hud"><components><component type="UICanvasComponent" space="Screen"><elements>
  <element type="UIElement" name="Plate" width="200" height="100"><children>
    <element type="UIElement" name="Seat" width="10" height="10"/>
    <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="Probe"/></components></element>
  </children></element>
  <element type="UIElement" name="Score" width="50" height="20"/>
</elements></component></components></node>)";

        /// The same elements in another order, as a file may hold them while the live canvas is laid out otherwise
        constexpr const char* kFileCanvasNode = R"(<node name="Hud"><components><component type="UICanvasComponent" space="Screen"><elements>
  <element type="UIElement" name="Score" width="50" height="20"/>
  <element type="UIElement" name="Plate" width="200" height="100"><children>
    <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="Probe"/></components></element>
    <element type="UIElement" name="Seat" width="10" height="10"/>
  </children></element>
</elements></component></components></node>)";

        constexpr const char* kFreshNode = R"(<node name="Fresh"><components><component type="UICanvasComponent"><elements>
  <element type="UIElement" name="New" width="5" height="5"><components><component type="UIImageComponent" sprite="Other"/></components></element>
</elements></component></components></node>)";

        UICanvasComponent& CanvasOf(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<UICanvasComponent>());
        }

        /// The `<component type="UICanvasComponent">` of @p node as the normal form of a node file writes it
        pugi::xml_node CanvasElementOf(pugi::xml_document& holder, const SceneNode& node) {
            AppendComponentElement(holder, *node.GetComponents().front(), NodeWriteOptions{.skipDefaults = true});
            return holder.first_child();
        }

        /// The names of the `<element>`s of @p list, each followed by its own in brackets
        String NamesIn(pugi::xml_node list) {
            String names;
            for (pugi::xml_node element = list.child("element"); element; element = element.next_sibling("element")) {
                names += names.empty() ? "" : " ";
                names += element.attribute("name").value();
                if (const pugi::xml_node below = element.child("children"); below.child("element")) {
                    names += "[" + NamesIn(below) + "]";
                }
            }
            return names;
        }

    }  // namespace

    TEST_F(NodeFileStructureTest, ACanvasElementIsInsertedAtTheFrontInTheMiddleAndBelowAnElement) {
        const IntrusivePtr<SceneNode> file = Live(kFileCanvasNode);
        const IntrusivePtr<SceneNode> fresh = Live(kFreshNode);
        const IntrusivePtr<UIElement> added = CanvasOf(fresh)._elements.front();
        pugi::xml_document holder;
        const pugi::xml_node canvas = CanvasElementOf(holder, *file);
        const PoolString plate = "Plate"_intern;
        const PoolString seat = "Seat"_intern;

        ASSERT_TRUE(InsertElement(canvas, {}, added, 0));
        EXPECT_EQ(NamesIn(canvas.child("elements")), "New Score Plate[Picture Seat]");
        ASSERT_TRUE(InsertElement(canvas, Span<const PoolString>(&plate, 1), added, 1));
        EXPECT_EQ(NamesIn(canvas.child("elements")), "New Score Plate[Picture New Seat]");
        const PoolString below[] = {plate, seat};
        ASSERT_TRUE(InsertElement(canvas, below, added, 0));
        EXPECT_EQ(NamesIn(canvas.child("elements")), "New Score Plate[Picture New Seat[New]]");

        const PoolString nobody = "Nobody"_intern;
        const std::expected<void, String> lost = InsertElement(canvas, Span<const PoolString>(&nobody, 1), added, 0);
        ASSERT_FALSE(lost);
        EXPECT_NE(lost.error().find("Nobody"), String::npos);
    }

    TEST_F(NodeFileStructureTest, AWrittenElementIsWhatTheCanvasWritesForItsOwn) {
        const IntrusivePtr<SceneNode> live = Live(kCanvasNode);
        const IntrusivePtr<SceneNode> empty = Live(R"(<node name="Hud"><components><component type="UICanvasComponent" space="Screen"/></components></node>)");
        pugi::xml_document holder;
        const pugi::xml_node canvas = CanvasElementOf(holder, *empty);
        for (const IntrusivePtr<UIElement>& element : CanvasOf(live)._elements) {
            ASSERT_TRUE(InsertElement(canvas, {}, element, 99));
        }

        pugi::xml_document whole;
        EXPECT_EQ(XmlFieldDiff::CompactText(canvas.child("elements")), XmlFieldDiff::CompactText(CanvasElementOf(whole, *live).child("elements")));
    }

    TEST_F(NodeFileStructureTest, AnElementIsRemovedWithItsSubtreeAndTheLastOneTakesTheList) {
        const IntrusivePtr<SceneNode> file = Live(kFileCanvasNode);
        pugi::xml_document holder;
        const pugi::xml_node canvas = CanvasElementOf(holder, *file);
        const PoolString plate = "Plate"_intern;
        const PoolString seat = "Seat"_intern;
        const PoolString score = "Score"_intern;

        const PoolString seatPath[] = {plate, seat};
        ASSERT_TRUE(RemoveElement(canvas, seatPath));
        EXPECT_EQ(NamesIn(canvas.child("elements")), "Score Plate[Picture]");
        ASSERT_TRUE(RemoveElement(canvas, Span<const PoolString>(&plate, 1)));
        ASSERT_TRUE(RemoveElement(canvas, Span<const PoolString>(&score, 1)));
        EXPECT_FALSE(canvas.child("elements"));

        const std::expected<void, String> gone = RemoveElement(canvas, Span<const PoolString>(&score, 1));
        ASSERT_FALSE(gone);
        EXPECT_NE(gone.error().find("Score"), String::npos);
    }

    TEST_F(NodeFileStructureTest, AMissingElementListIsMadeAheadOfTheVariants) {
        const IntrusivePtr<UIElement> added = CanvasOf(Live(kFreshNode))._elements.front();
        ASSERT_TRUE(_form.load_string(R"(<component type="UICanvasComponent"><variants/></component>)"));

        ASSERT_TRUE(InsertElement(Node(), {}, added, 0));
        EXPECT_STREQ(Node().first_child().name(), "elements");
    }

    TEST_F(NodeFileStructureTest, APartIsAddedOncePerClassAndRemovedByItsClass) {
        const IntrusivePtr<SceneNode> file = Live(kFileCanvasNode);
        const IntrusivePtr<SceneNode> fresh = Live(kFreshNode);
        const IntrusivePtr<UIComponent> image = CanvasOf(fresh)._elements.front()->components.front();
        pugi::xml_document holder;
        const pugi::xml_node canvas = CanvasElementOf(holder, *file);
        const PoolString plate = "Plate"_intern;
        const PoolString seat = "Seat"_intern;
        const PoolString picture = "Picture"_intern;
        const PoolString seatPath[] = {plate, seat};
        const PoolString picturePath[] = {plate, picture};

        ASSERT_TRUE(InsertPart(canvas, seatPath, image));
        const pugi::xml_node seatElement = canvas.child("elements").child("element").next_sibling("element").child("children").child("element").next_sibling("element");
        EXPECT_STREQ(seatElement.child("components").child("component").attribute("sprite").value(), "Other");

        const std::expected<void, String> second = InsertPart(canvas, seatPath, image);
        ASSERT_FALSE(second);
        EXPECT_NE(second.error().find("UIImageComponent"), String::npos);
        EXPECT_FALSE(InsertPart(canvas, picturePath, image));  // the picture has one

        ASSERT_TRUE(RemovePart(canvas, picturePath, "UIImageComponent"));
        EXPECT_FALSE(RemovePart(canvas, picturePath, "UIImageComponent"));
        ASSERT_TRUE(InsertPart(canvas, picturePath, image));
    }

    TEST_F(NodeFileStructureTest, ThePlaceOfAnElementIsFoundByNamesInTheFileWhateverItsOrderThere) {
        const IntrusivePtr<SceneNode> live = Live(kCanvasNode);
        const IntrusivePtr<SceneNode> file = Live(kFileCanvasNode);
        pugi::xml_document holder;
        const pugi::xml_node canvas = CanvasElementOf(holder, *file);
        const PoolString plate = "Plate"_intern;
        const Vector<IntrusivePtr<UIElement>>& top = CanvasOf(live)._elements;
        const Vector<IntrusivePtr<UIElement>>& inner = top.front()->children;

        EXPECT_EQ(PlaceAfterPartner(canvas, {}, top, *top[0]), 0U);                                     // first in the live list
        EXPECT_EQ(PlaceAfterPartner(canvas, {}, top, *top[1]), 2U);                                     // the file has Plate second: behind it
        EXPECT_EQ(PlaceAfterPartner(canvas, Span<const PoolString>(&plate, 1), inner, *inner[1]), 2U);  // Seat is first live and second in the file's list
    }

}  // namespace BECore::Tests
