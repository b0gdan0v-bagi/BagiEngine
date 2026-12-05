#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/SceneEditorSaveTypes.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/SceneEditorSaveTypes.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kBoxNode = R"(<node name="Box" layer="2"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="30" height="40"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
</components></node>)";

        // The same box with the transform written untidily: extra whitespace, a reversed order of attributes, defaults written out
        constexpr const char* kUntidyBoxNode = R"(<node   layer="2"   name="Box"  >

  <components>
      <component y="2.0" x="1" scaleX="1.0" type="TransformComponent"  ><rotation w="1" z="0" y="0" x="0"/></component>
      <component   height="40" width="30" pivotX="0" type="RectComponent"   />
      <component type="QuadRendererComponent">
         <color a="255" b="3" g="2" r="1"/>
      </component>
  </components>
</node>)";

        // The colour of the quad is an attribute here (`r,g,b,a`) and an element in kBoxNode: the serializer writes one spelling for both
        constexpr const char* kAttributeBoxNode = R"(<node name="Box" layer="2"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="30" height="40"/>
  <component type="QuadRendererComponent" color="1,2,3,255"/>
</components></node>)";

        constexpr const char* kPanelNode = R"(<node name="Panel"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
    <elements>
      <element type="UIElement" name="Title" x="8" y="8" width="184" height="30" fontSize="24">
        <components>
          <component type="UITextComponent" text="Base"/>
        </components>
      </element>
      <element type="UIElement" name="Note" x="8" y="48" width="184" height="30" fontSize="24">
        <components>
          <component type="UITextComponent" text="Note"/>
        </components>
      </element>
    </elements>
  </component>
</components></node>)";

        constexpr const char* kTreeNode = R"(<node name="Tree"><components>
  <component type="TransformComponent" x="1"/>
</components><children>
  <node name="Label"><components>
    <component type="TransformComponent" x="2"/>
    <component type="RectComponent" width="3" height="4"/>
  </components><children>
    <node name="Leaf"><components><component type="TransformComponent" x="5"/></components></node>
  </children></node>
  <node type="TaggedTestNode" name="Tagged" tag="3"/>
</children></node>)";

        /// @p node and its authored subtree as a save writes them, every field
        String NodeText(const SceneNode& node) {
            pugi::xml_document document;
            AppendNodeElement(document, node, NodeWriteOptions{.skipGenerated = true, .keepUnsavedFields = true});
            return XmlText(document);
        }

    }  // namespace

    /// BuildNodeReference on instances of node files in a temp folder, with the engine services
    class SceneNodeInstanceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("BagiSceneNodeInstanceTest");
            RemoveDirectory(_dir);
            WriteFile(_dir / "nodes" / "Box.xml", kBoxNode);
            WriteFile(_dir / "nodes" / "Panel.xml", kPanelNode);
            WriteFile(_dir / "nodes" / "Tree.xml", kTreeNode);
            _loader = MakeDirectoryNodeLoader(_dir);
        }

        void TearDown() override {
            _manager.Reset();
            RemoveDirectory(_dir);
        }

        /// Loads a scene Main whose only node is @p nodeXml (a `<node ref>` or an inline node) and returns that node
        SceneNode& LoadNode(const String& nodeXml) {
            const String text = SceneConfigText(nodeXml);
            const pugi::xml_parse_result parsed = _doc.load_string(text.c_str());
            EXPECT_TRUE(parsed) << parsed.description();
            _manager = LoadSceneManager(XmlNode{_doc.document_element()}, _loader);
            _manager->Initialize();
            Scene* scene = _manager->GetSceneByName("Main"_intern);
            EXPECT_NE(scene, nullptr);
            const auto& children = Require(scene).GetRootNode().GetChildren();
            EXPECT_FALSE(children.empty());
            return Require(children.empty() ? nullptr : children.front().Get());
        }

        /// BuildNodeReference into a fresh `<nodes>`; the result is the printed element that was appended, empty when nothing was
        bool Build(const SceneNode& node, String& result, String& reason) {
            _out.reset();
            pugi::xml_node nodesEl = _out.append_child("nodes");
            const bool built = BuildNodeReference(node, _loader, nodesEl, reason);
            if (!built) {
                EXPECT_FALSE(nodesEl.first_child()) << "a refusal appended something";
            }
            result = XmlText(nodesEl).c_str();
            return built;
        }

        static SceneNode& Below(SceneNode& node, const char* name) {
            return Require(FindNodeBelow(node, name));
        }

        /// The round trip property: the reference that was built expands and loads to a node that serializes as the live one
        void ExpectRoundTrip(const SceneNode& live) {
            const pugi::xml_node refEl = _out.child("nodes").first_child();
            ASSERT_TRUE(refEl);
            pugi::xml_document expanded;
            String error;
            ASSERT_TRUE(ExpandNodeReference(refEl, _loader, false, expanded, error)) << error.c_str();
            const IntrusivePtr<SceneNode> loaded = DeserializeNode(expanded.document_element(), "round trip");
            EXPECT_EQ(NodeText(*loaded), NodeText(live));
        }

        /// Build must succeed and give exactly @p expected; the round trip holds
        void ExpectBuilt(const SceneNode& node, const String& expected) {
            String result;
            String reason;
            ASSERT_TRUE(Build(node, result, reason)) << reason.c_str();
            EXPECT_EQ(result, Format("<nodes>{}</nodes>", expected));
            ExpectRoundTrip(node);
        }

        /// Build must refuse for a reason that holds @p reason, appending nothing
        void ExpectRefused(const SceneNode& node, StringView reason) {
            String result;
            String refusal;
            EXPECT_FALSE(Build(node, result, refusal)) << result.c_str();
            EXPECT_NE(refusal.find(reason.data(), 0, reason.size()), String::npos) << refusal.c_str();
            EXPECT_EQ(result, "<nodes/>");
        }

        Path _dir;
        NodeFileLoader _loader;
        pugi::xml_document _doc;
        pugi::xml_document _out;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneNodeInstanceTest, AnUntouchedInstanceIsABareReference) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");

        ExpectBuilt(node, R"(<node ref="nodes/Box"/>)");
    }

    TEST_F(SceneNodeInstanceTest, AnInstanceLoadedWithOverridesKeepsThemAsTheyAre) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box" name="Crate"><components><component type="TransformComponent" x="9"/></components></node>)");

        ExpectBuilt(node, R"(<node ref="nodes/Box" name="Crate"><components><component type="TransformComponent" x="9"/></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, OneChangedFieldIsOneAttributeInOneComponent) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        MoveToX(Require(node.GetComponent<TransformComponent>()), 7.0f);

        ExpectBuilt(node, R"(<node ref="nodes/Box"><components><component type="TransformComponent" x="7"/></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, AValueChangedBackIsNoOverride) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box" name="Crate"/>)");
        MoveToX(Require(node.GetComponent<TransformComponent>()), 7.0f);
        MoveToX(Require(node.GetComponent<TransformComponent>()), 1.0f);
        node.SetName("Box"_intern);

        ExpectBuilt(node, R"(<node ref="nodes/Box"/>)");
    }

    TEST_F(SceneNodeInstanceTest, ADisabledComponentIsAnOverrideAndEnablingOneTheFileDisablesToo) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        Require(node.GetComponent<QuadRendererComponent>()).SetEnabled(false);

        ExpectBuilt(node, R"(<node ref="nodes/Box"><components><component type="QuadRendererComponent" enabled="false"/></components></node>)");

        WriteFile(_dir / "nodes" / "Asleep.xml", R"(<node name="Asleep"><components><component type="QuadRendererComponent" enabled="false"/></components></node>)");
        SceneNode& asleep = LoadNode(R"(<node ref="nodes/Asleep"/>)");
        QuadRendererComponent& quad = Require(asleep.GetComponent<QuadRendererComponent>());
        ASSERT_FALSE(quad.IsEnabled());
        quad.SetEnabled(true);

        ExpectBuilt(asleep, R"(<node ref="nodes/Asleep"><components><component type="QuadRendererComponent" enabled="true"/></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, NameAndLayerAreWrittenWhenTheyDiffer) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        node.SetName("Crate"_intern);
        node.SetLayer(5);

        ExpectBuilt(node, R"(<node ref="nodes/Box" name="Crate" layer="5"/>)");
    }

    TEST_F(SceneNodeInstanceTest, ALayerAloneAndANameAlone) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        node.SetLayer(0);
        ExpectBuilt(node, R"(<node ref="nodes/Box" layer="0"/>)");

        node.SetLayer(2);
        node.SetName(PoolString{});
        ExpectBuilt(node, R"(<node ref="nodes/Box" name=""/>)");
    }

    TEST_F(SceneNodeInstanceTest, ChangesInThreeComponentsAreThreeComponentElements) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        MoveToY(Require(node.GetComponent<TransformComponent>()), 9.0f);
        ASSERT_TRUE(SetNodeSize(node, {31.0f, GetNodeSize(node).value_or(Vec2{}).y}));
        Require(node.GetComponent<QuadRendererComponent>())._color = Color{9, 8, 7, 255};

        String result;
        String reason;
        ASSERT_TRUE(Build(node, result, reason)) << reason.c_str();
        ExpectRoundTrip(node);
        // A field is written once, in one spelling, and a component that did not change is not named
        const pugi::xml_node components = _out.child("nodes").child("node").child("components");
        EXPECT_EQ(std::distance(components.children("component").begin(), components.children("component").end()), 3);
        const pugi::xml_node transform = components.find_child_by_attribute("component", "type", "TransformComponent");
        EXPECT_STREQ(transform.attribute("y").value(), "9");
        EXPECT_FALSE(transform.attribute("x"));
        const pugi::xml_node rect = components.find_child_by_attribute("component", "type", "RectComponent");
        EXPECT_STREQ(rect.attribute("width").value(), "31");
        EXPECT_FALSE(rect.attribute("height"));
        EXPECT_TRUE(components.find_child_by_attribute("component", "type", "QuadRendererComponent"));
    }

    TEST_F(SceneNodeInstanceTest, AFieldTheFileWritesAsAnElementIsOneOverrideInTheSpellingOfTheSerializer) {
        // kBoxNode has `<color r g b a/>`; the serializer writes a colour as an element, so that is the override
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        Require(node.GetComponent<QuadRendererComponent>())._color = Color{200, 100, 50, 255};

        ExpectBuilt(node, R"(<node ref="nodes/Box"><components><component type="QuadRendererComponent"><color r="200" g="100" b="50" a="255"/></component></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, AFileThatSpellsAFieldAsAnAttributeGivesTheSameOverride) {
        // The file has `color="1,2,3,255"`: untouched it equals the live node, edited it gives the same override as above
        WriteFile(_dir / "nodes" / "Box.xml", kAttributeBoxNode);
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        ExpectBuilt(node, R"(<node ref="nodes/Box"/>)");

        Require(node.GetComponent<QuadRendererComponent>())._color = Color{200, 100, 50, 255};

        ExpectBuilt(node, R"(<node ref="nodes/Box"><components><component type="QuadRendererComponent"><color r="200" g="100" b="50" a="255"/></component></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, ACanvasThatLostAnElementIsOnePatchRemove) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Panel"/>)");
        auto canvas = node.GetComponent<UICanvasComponent>();
        ASSERT_TRUE(canvas);
        ASSERT_EQ(canvas->_elements.size(), 2u);
        canvas->_elements.pop_back();

        ExpectBuilt(node, R"(<node ref="nodes/Panel"><components><component type="UICanvasComponent"><patch-remove at-path="elements[Note]"/></component></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, AnEmptiedListRemovesEveryItemOfTheFile) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Panel"/>)");
        Require(node.GetComponent<UICanvasComponent>())._elements.clear();

        ExpectBuilt(node, R"(<node ref="nodes/Panel"><components><component type="UICanvasComponent">)"
                          R"(<patch-remove at-path="elements[Title]"/><patch-remove at-path="elements[Note]"/></component></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, AFileThatNoPatchCanTurnIntoTheLiveNodeIsOverriddenFieldByWholeField) {
        // A load reads the first of two attributes of one name; a patch that takes one away leaves the other to be read
        WriteFile(_dir / "nodes" / "Twice.xml", R"(<node name="Twice"><components><component type="UICanvasComponent"><elements>
            <element type="UIElement" name="Title" visible="false" visible="false"/>
        </elements></component></components></node>)");
        SceneNode& node = LoadNode(R"(<node ref="nodes/Twice"/>)");
        UICanvasComponent& canvas = Require(node.GetComponent<UICanvasComponent>());
        ASSERT_TRUE(canvas.SetElementVisible("Title"_intern, true));

        String result;
        String reason;
        ASSERT_TRUE(Build(node, result, reason)) << reason.c_str();

        ExpectRoundTrip(node);
        EXPECT_TRUE(_out.child("nodes").child("node").child("components").child("component").child("elements")) << result.c_str();
        EXPECT_EQ(result.find("patch-"), String::npos) << result.c_str();
    }

    TEST_F(SceneNodeInstanceTest, AnAddedComponentIsAPatchAddPlacedByItsNeighbours) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        node.AddComponent(BECore::New<ClickableComponent>());
        ExpectBuilt(node, R"(<node ref="nodes/Box"><patch-add at-path="components[type=ClickableComponent]"><component type="ClickableComponent"/></patch-add></node>)");

        node.RemoveComponent("ClickableComponent"_intern);
        ASSERT_TRUE(node.InsertComponent(BECore::New<ClickableComponent>(), 1));
        ExpectBuilt(node,
                    R"(<node ref="nodes/Box"><patch-add at-path="components[type=ClickableComponent]" after="type=TransformComponent"><component type="ClickableComponent"/></patch-add></node>)");

        node.RemoveComponent("ClickableComponent"_intern);
        ASSERT_TRUE(node.InsertComponent(BECore::New<ClickableComponent>(), 0));
        ExpectBuilt(node,
                    R"(<node ref="nodes/Box"><patch-add at-path="components[type=ClickableComponent]" before="type=TransformComponent"><component type="ClickableComponent"/></patch-add></node>)");
    }

    TEST_F(SceneNodeInstanceTest, ARemovedComponentIsAPatchRemoveNextToTheOverrideOfAnother) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        node.RemoveComponent("QuadRendererComponent"_intern);
        MoveToX(Require(node.GetComponent<TransformComponent>()), 7.0f);

        ExpectBuilt(node, R"(<node ref="nodes/Box"><components><component type="TransformComponent" x="7"/></components><patch-remove at-path="components[type=QuadRendererComponent]"/></node>)");
    }

    TEST_F(SceneNodeInstanceTest, AComponentTypeANodeHoldsTwiceHasToStayAsItWas) {
        WriteFile(_dir / "nodes" / "Double.xml", R"(<node name="Double"><components><component type="TransformComponent" x="1"/><component type="TransformComponent" x="2"/></components></node>)");
        SceneNode& node = LoadNode(R"(<node ref="nodes/Double"/>)");
        node.AddComponent(BECore::New<ClickableComponent>());
        ExpectBuilt(node, R"(<node ref="nodes/Double"><patch-add at-path="components[type=ClickableComponent]"><component type="ClickableComponent"/></patch-add></node>)");

        ASSERT_EQ(node.GetComponents().size(), 3u);
        MoveToX(Require(node.GetComponents()[1]->Cast<TransformComponent>()), 7.0f);

        ExpectRefused(node, "more than once");
    }

    TEST_F(SceneNodeInstanceTest, AnUntouchedInstanceOfAFileWithChildrenIsABareReference) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tree"/>)");

        ExpectBuilt(node, R"(<node ref="nodes/Tree"/>)");
    }

    TEST_F(SceneNodeInstanceTest, EditsOfChildrenAreSetsUnderTheirNames) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tree"/>)");
        SceneNode& label = Below(node, "Label");
        label.SetLayer(3);
        MoveToX(Require(Below(node, "Leaf").GetComponent<TransformComponent>()), 7.0f);
        Require(Below(node, "Tagged").Cast<TaggedTestNode>()).tag = 4;

        ExpectBuilt(node, R"(<node ref="nodes/Tree"><patch-set at-path="children[Label]" layer="3"/>)"
                          R"(<patch-set at-path="children[Label].children[Leaf].components[type=TransformComponent]" x="7"/><patch-set at-path="children[Tagged]" tag="4"/></node>)");
    }

    TEST_F(SceneNodeInstanceTest, ComponentsAndChildrenAreAddedAndRemovedAtAnyDepth) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tree"/>)");
        SceneNode& label = Below(node, "Label");
        node.AddComponent(BECore::New<ClickableComponent>());
        label.RemoveComponent("RectComponent"_intern);
        label.AddChild("New"_intern)->SetGenerated(false);
        node.RemoveChild(&Below(node, "Tagged"));
        node.AddChild("Extra"_intern)->SetGenerated(false);

        ExpectBuilt(node, R"(<node ref="nodes/Tree"><patch-add at-path="components[type=ClickableComponent]"><component type="ClickableComponent"/></patch-add>)"
                          R"(<patch-remove at-path="children[Tagged]"/><patch-remove at-path="children[Label].components[type=RectComponent]"/>)"
                          R"(<patch-add at-path="children[Label].children[New]"><node name="New"/></patch-add><patch-add at-path="children[Extra]"><node name="Extra"/></patch-add></node>)");
    }

    TEST_F(SceneNodeInstanceTest, ARenamedChildIsRemovedAndAdded) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tree"/>)");
        Below(node, "Leaf").SetName("Twig"_intern);

        ExpectBuilt(node, R"(<node ref="nodes/Tree"><patch-remove at-path="children[Label].children[Leaf]"/>)"
                          R"(<patch-add at-path="children[Label].children[Twig]"><node name="Twig"><components><component type="TransformComponent" x="5"/></components></node></patch-add></node>)");
    }

    TEST_F(SceneNodeInstanceTest, GeneratedChildrenAreNoDifference) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tree"/>)");
        ASSERT_TRUE(node.AddChild("Made"_intern));
        ASSERT_TRUE(Below(node, "Label").AddChild("Made"_intern));

        ExpectBuilt(node, R"(<node ref="nodes/Tree"/>)");
    }

    TEST_F(SceneNodeInstanceTest, ChildrenInAnotherOrderAreRefused) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tree"/>)");
        ASSERT_TRUE(Require(_manager->GetSceneByName("Main"_intern)).MoveNode(Below(node, "Tagged"), &node, 0));

        ExpectRefused(node, "order");
    }

    TEST_F(SceneNodeInstanceTest, ChildrenThatNoNameTellsApartAreLeftAloneOrRefused) {
        WriteFile(_dir / "nodes" / "Twins.xml", R"(<node name="Twins"><children><node name="Twin"/><node name="Twin" layer="1"/></children></node>)");
        SceneNode& node = LoadNode(R"(<node ref="nodes/Twins" layer="2"/>)");
        ExpectBuilt(node, R"(<node ref="nodes/Twins" layer="2"/>)");

        node.GetChildren()[1]->SetLayer(4);

        ExpectRefused(node, "names");
    }

    TEST_F(SceneNodeInstanceTest, AReorderedComponentIsRefused) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        // Taking the transform out and putting it back puts it behind the quad
        const IntrusivePtr<IComponent> transform = node.GetComponent("TransformComponent");
        node.RemoveComponent("TransformComponent"_intern);
        node.AddComponent(transform);
        ASSERT_EQ(node.GetComponents().size(), 3u);

        String result;
        String reason;
        EXPECT_FALSE(Build(node, result, reason));
        EXPECT_FALSE(reason.empty());
        EXPECT_EQ(result, "<nodes/>");
    }

    TEST_F(SceneNodeInstanceTest, ANodeFileThatIsGoneIsRefused) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        RemoveFileIfPresent(_dir / "nodes" / "Box.xml");

        String result;
        String reason;
        EXPECT_FALSE(Build(node, result, reason));
        EXPECT_FALSE(reason.empty());
        EXPECT_EQ(result, "<nodes/>");
    }

    TEST_F(SceneNodeInstanceTest, ANodeWithoutASourceRefIsRefused) {
        SceneNode& node = LoadNode(R"(<node name="Own"/>)");

        String result;
        String reason;
        EXPECT_FALSE(Build(node, result, reason));
        EXPECT_FALSE(reason.empty());
        EXPECT_EQ(result, "<nodes/>");
    }

    TEST_F(SceneNodeInstanceTest, ANodeFileWithUnrelatedFormattingGivesNoOverrideForAnUntouchedInstance) {
        WriteFile(_dir / "nodes" / "Box.xml", kUntidyBoxNode);
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");

        ExpectBuilt(node, R"(<node ref="nodes/Box"/>)");
    }

    TEST_F(SceneNodeInstanceTest, AnEditOfAnUntidyFileIsStillOneOverride) {
        WriteFile(_dir / "nodes" / "Box.xml", kUntidyBoxNode);
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        Require(node.GetComponent<TransformComponent>()).SetRotationDegrees(45.0f);

        ExpectBuilt(node, R"(<node ref="nodes/Box"><components><component type="TransformComponent"><rotation x="0" y="0" z="0.38268346" w="0.9238795"/></component></components></node>)");
    }

    TEST_F(SceneNodeInstanceTest, AComponentElementIsTheOneItsNodeElementHolds) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        const IntrusivePtr<TransformComponent> transform = node.GetComponent<TransformComponent>();
        pugi::xml_document alone;
        pugi::xml_document inNode;

        AppendComponentElement(alone, Require(transform.Get()), NodeWriteOptions{.skipDefaults = true});
        AppendNodeElement(inNode, node, NodeWriteOptions{.skipDefaults = true});

        EXPECT_EQ(XmlText(alone.first_child()), String(R"(<component type="TransformComponent" x="1" y="2"/>)"));
        EXPECT_EQ(XmlText(inNode.child("node").child("components").first_child()), XmlText(alone.first_child()));
    }

    TEST_F(SceneNodeInstanceTest, AnInstanceWhoseOwnFieldCannotBeOverriddenIsRefused) {
        WriteFile(_dir / "nodes" / "Tagged.xml", R"(<node type="TaggedTestNode" name="Tagged" tag="3"/>)");
        SceneNode& node = LoadNode(R"(<node ref="nodes/Tagged"/>)");
        ExpectBuilt(node, R"(<node ref="nodes/Tagged"/>)");

        Require(node.Cast<TaggedTestNode>()).tag = 4;

        String result;
        String reason;
        EXPECT_FALSE(Build(node, result, reason));
        EXPECT_NE(reason.find("'tag'"), String::npos) << reason.c_str();
        EXPECT_EQ(result, "<nodes/>");
    }

    TEST_F(SceneNodeInstanceTest, AnUnknownNodeTypeIsAnErrorAndAPlainNode) {
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(R"(<node type="NoSuchNode" name="N" layer="2"/>)"));
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromXmlNode(XmlNode{document.document_element()}));

        const IntrusivePtr<SceneNode> node = DeserializeNode(deserializer, "unknown type");

        EXPECT_TRUE(deserializer.HasErrors());
        ASSERT_TRUE(node);
        EXPECT_EQ(node->GetTypeMeta(), SceneNode::GetStaticTypeMeta());
        EXPECT_EQ(node->GetLayer(), 2);
    }

    TEST_F(SceneNodeInstanceTest, TheResultIsAppendedAfterWhatIsThere) {
        SceneNode& node = LoadNode(R"(<node ref="nodes/Box"/>)");
        pugi::xml_document out;
        pugi::xml_node nodesEl = out.append_child("nodes");
        nodesEl.append_child("node").append_attribute("name").set_value("First");
        String reason;

        ASSERT_TRUE(BuildNodeReference(node, _loader, nodesEl, reason)) << reason.c_str();

        EXPECT_EQ(XmlText(nodesEl), String(R"(<nodes><node name="First"/><node ref="nodes/Box"/></nodes>)"));
    }

}  // namespace BECore::Tests
