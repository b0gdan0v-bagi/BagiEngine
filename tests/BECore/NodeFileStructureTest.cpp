// The splices into the normal form of a node of a node file (Scene/NodeFileStructure): what each makes and what it refuses.

#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileStructure.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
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
        ASSERT_TRUE(RemoveComponent(Node(), "RectComponent"));
        EXPECT_EQ(Node().child("components").select_nodes("component").size(), 1U);
        ASSERT_TRUE(RemoveComponent(Node(), "TransformComponent"));
        EXPECT_FALSE(Node().child("components"));
        EXPECT_TRUE(Node().child("children"));

        const std::expected<void, String> missing = RemoveComponent(Node(), "TransformComponent");
        ASSERT_FALSE(missing);
        EXPECT_NE(missing.error().find("TransformComponent"), String::npos);
    }

    TEST_F(NodeFileStructureTest, AReplacedComponentKeepsItsPlace) {
        const IntrusivePtr<SceneNode> live = Live(R"(<node name="Live"><components><component type="TransformComponent" x="9"/></components></node>)");

        ASSERT_TRUE(ReplaceComponent(Node(), *live->GetComponents().front()));
        EXPECT_EQ(Text(), Text(R"(<node name="F"><components><component type="TransformComponent" x="9"/><component type="RectComponent" width="30" height="40"/></components>
            <children><node name="A"/><node name="B"/><node name="A" layer="3"/></children></node>)"));

        const IntrusivePtr<SceneNode> other = Live(R"(<node name="Live"><components><component type="ClickableComponent"/></components></node>)");
        EXPECT_FALSE(ReplaceComponent(Node(), *other->GetComponents().front()));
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

}  // namespace BECore::Tests
