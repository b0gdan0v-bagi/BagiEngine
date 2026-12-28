#include <BECore/Config/ContentVersion.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneEventsTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // The node file of the instances: a box at layer 2 with a transform, a rect, a quad and a counter that subscribes in OnAttached
        constexpr const char* kBoxNode = R"(<node name="Box" layer="2"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="30" height="40"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
  <component type="SceneEventCounter"/>
</components></node>)";

        constexpr const char* kCanvasNode = R"(<node name="Panel"><components>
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

        constexpr const char* kBoxRef = "nodes/Box";

        constexpr const char* kPlainNodes = R"(<node name="A"/><node name="C"/>)";

        Vector<String> ChildNames(const SceneNode& parent) {
            Vector<String> names;
            for (const auto& child : parent.GetChildren()) {
                names.emplace_back(child->GetName().CStr());
            }
            return names;
        }

    }  // namespace

    /// Scene::InstantiateNode over node files in a temp folder, with the engine services
    class SceneInstantiateTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("BagiSceneInstantiateTest");
            RemoveDirectory(_dir);
            WriteFile(_dir / "nodes" / "Box.xml", kBoxNode);
            WriteFile(_dir / "nodes" / "Panel.xml", kCanvasNode);
            _loader = MakeDirectoryNodeLoader(_dir);
        }

        void TearDown() override {
            _manager.Reset();
            RemoveDirectory(_dir);
        }

        /// Loads @p sceneXml (a SceneConfig text) and keeps the manager; the scene "Main" is the one tests work on
        Scene& Load(const String& sceneXml) {
            const pugi::xml_parse_result parsed = _doc.load_string(sceneXml.c_str());
            EXPECT_TRUE(parsed) << parsed.description();
            _manager = LoadSceneManager(XmlNode{_doc.document_element()}, _loader);
            _manager->Initialize();
            Scene* scene = _manager->GetSceneByName("Main"_intern);
            EXPECT_NE(scene, nullptr);
            return Require(scene);
        }

        /// A `<node ref>` element of @p text, alive as long as the fixture
        pugi::xml_node Ref(const String& text) {
            const pugi::xml_parse_result parsed = _refDoc.load_string(text.c_str());
            EXPECT_TRUE(parsed) << parsed.description();
            return _refDoc.document_element();
        }

        /// The scene Main with A and C, and the instance of @p reference between them, loaded from a file the plain way (the expected one)
        Scene& LoadExpected(const String& reference) {
            return Load(SceneConfigText(Format("<node name=\"A\"/>{}<node name=\"C\"/>", reference), kMainSceneView800x600));
        }

        Path _dir;
        NodeFileLoader _loader;
        pugi::xml_document _doc;
        pugi::xml_document _refDoc;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneInstantiateTest, ALoadTellsEachUnknownTypeOnce) {
        LogRecorder log;

        Load(SceneConfigText(R"(<node name="A"><components>
          <component type="NoSuchComponent"/><component type="NoSuchComponent"/><component type="OtherMissing"/><component type="IComponent"/>
        </components><children><node name="B"><components><component type="NoSuchComponent"/></components></node><node name="C" type="NoSuchNode"/></children></node>)",
                             kMainSceneView800x600));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"unknown IComponent type 'NoSuchComponent'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"unknown IComponent type 'OtherMissing'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"unknown SceneNode type 'NoSuchNode'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 3u);
    }

    TEST_F(SceneInstantiateTest, AnInstanceTellsAnUnknownComponentTypeOnceAndKnownTypesNothing) {
        WriteFile(_dir / "nodes" / "Odd.xml", R"(<node name="Odd"><components><component type="NoSuchComponent"/><component type="NoSuchComponent"/></components></node>)");
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        LogRecorder log;

        ASSERT_TRUE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);

        ASSERT_TRUE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Odd"/>)"), _loader));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"nodes/Odd", "unknown IComponent type 'NoSuchComponent'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);
    }

    TEST_F(SceneInstantiateTest, APlainInstanceHasTheValuesOfItsFile) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const size_t before = scene.GetRootNode().GetChildren().size();

        const IntrusivePtr<SceneNode> node = scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader);

        ASSERT_TRUE(node);
        EXPECT_EQ(node->GetName(), "Box"_intern);
        EXPECT_EQ(node->GetLayer(), 2);
        EXPECT_EQ(node->GetSourceRef(), PoolString::Intern(kBoxRef));
        EXPECT_EQ(node->GetParent(), &scene.GetRootNode());
        EXPECT_TRUE(scene.MoveNode(*node, node->GetParent()));  // a live node of the scene, already last
        EXPECT_EQ(scene.GetRootNode().GetChildren().size(), before + 1);
        EXPECT_EQ(scene.GetRootNode().GetChildren().back().Get(), node.Get());
        ASSERT_EQ(node->GetComponents().size(), 4u);
        const auto transform = node->GetComponent<TransformComponent>();
        ASSERT_TRUE(transform);
        EXPECT_EQ(transform->GetPosition2D().x, 1.0f);
        EXPECT_EQ(GetNodeSize(*node).value_or(Vec2{}).x, 30.0f);
        for (const auto& component : node->GetComponents()) {
            EXPECT_EQ(&component->GetNode(), node.Get());
            EXPECT_EQ(&component->GetScene(), &scene);
        }
    }

    TEST_F(SceneInstantiateTest, AReferenceWithoutOverridesFromAString) {
        // The overload without a loader reads through the FileSystem of CoreManager, which has no such node file here: an error, not a node
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const LogRecorder log;

        EXPECT_FALSE(scene.InstantiateNode("nodes/NoSuchNode"));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"nodes/NoSuchNode"}), 1u);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneInstantiateTest, OverridesGiveTheNodeOfTheSameReferenceInAScene) {
        const char* reference = R"(<node ref="nodes/Box" name="Crate" layer="5"><components>
  <component type="TransformComponent" x="100"/>
  <component type="QuadRendererComponent"><color r="9" g="8" b="7" a="255"/></component>
</components></node>)";
        Scene& expected = LoadExpected(reference);
        const SceneNode& expectedNode = *expected.GetRootNode().GetChildren()[1];
        const Vector<String> expectedTexts = ComponentTexts(expectedNode);
        const int32_t expectedRank = expected.GetDrawRank(expectedNode);
        const PoolString expectedSource = expectedNode.GetSourceRef();
        _manager.Reset();

        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const IntrusivePtr<SceneNode> node = scene.InstantiateNode(Ref(reference), _loader, nullptr, 1);

        ASSERT_TRUE(node);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"A", "Crate", "C"}));
        EXPECT_EQ(node->GetName(), "Crate"_intern);
        EXPECT_EQ(node->GetLayer(), 5);
        EXPECT_EQ(node->GetSourceRef(), expectedSource);
        EXPECT_EQ(ComponentTexts(*node), expectedTexts);
        EXPECT_EQ(scene.GetDrawRank(*node), expectedRank);
        EXPECT_EQ(Require(node->GetComponent<TransformComponent>()).GetPosition2D().x, 100.0f);
        EXPECT_EQ(Require(node->GetComponent<TransformComponent>()).GetPosition2D().y, 2.0f);
    }

    TEST_F(SceneInstantiateTest, AnInstanceUnderAParentThatIsNotTheRoot) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        SceneNode* parent = scene.GetRootNode().GetChildren()[1].Get();
        const IntrusivePtr<SceneNode> existing = parent->AddChild("Existing"_intern);

        const IntrusivePtr<SceneNode> node = scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader, parent);

        ASSERT_TRUE(node);
        EXPECT_EQ(node->GetParent(), parent);
        EXPECT_EQ(ChildNames(*parent), (Vector<String>{"Existing", "Box"}));
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"A", "C"}));
        EXPECT_TRUE(scene.MoveNode(*node, parent));  // a live node of the scene, already last
    }

    TEST_F(SceneInstantiateTest, TheIndexPicksThePlaceAmongTheChildren) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const pugi::xml_node first = Ref(R"(<node ref="nodes/Box" name="M"/>)");

        scene.InstantiateNode(first, _loader, nullptr, 1);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"A", "M", "C"}));

        scene.InstantiateNode(first, _loader, nullptr, 0);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"M", "A", "M", "C"}));

        scene.InstantiateNode(first, _loader, nullptr, 99);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"M", "A", "M", "C", "M"}));

        scene.InstantiateNode(first, _loader, nullptr, Scene::kAppend);
        EXPECT_EQ(scene.GetRootNode().GetChildren().size(), 6u);
        EXPECT_EQ(scene.GetRootNode().GetChildren().back()->GetName(), "M"_intern);
    }

    TEST_F(SceneInstantiateTest, TwoInstancesOfOneFileDoNotInfluenceEachOther) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));

        const auto a = scene.InstantiateNode(Ref(R"(<node ref="nodes/Box" name="One"><components><component type="TransformComponent" x="50"/></components></node>)"), _loader);
        const auto b = scene.InstantiateNode(Ref(R"(<node ref="nodes/Box" name="Two" layer="9"/>)"), _loader);

        ASSERT_TRUE(a);
        ASSERT_TRUE(b);
        EXPECT_NE(a.Get(), b.Get());
        EXPECT_NE(a->GetComponent<TransformComponent>().Get(), b->GetComponent<TransformComponent>().Get());
        EXPECT_EQ(Require(a->GetComponent<TransformComponent>()).GetPosition2D().x, 50.0f);
        EXPECT_EQ(Require(b->GetComponent<TransformComponent>()).GetPosition2D().x, 1.0f);
        EXPECT_EQ(a->GetLayer(), 2);
        EXPECT_EQ(b->GetLayer(), 9);
    }

    TEST_F(SceneInstantiateTest, TheDrawRankFollowsThePositionAndTheLayer) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const pugi::xml_node flat = Ref(R"(<node ref="nodes/Box" layer="0"/>)");

        const auto first = scene.InstantiateNode(flat, _loader, nullptr, 0);
        const auto middle = scene.InstantiateNode(flat, _loader, nullptr, 2);

        // The root is rank 0; on one layer the scene order decides: first, A, middle, C
        EXPECT_LT(scene.GetDrawRank(*first), scene.GetDrawRank(*scene.GetRootNode().GetChildren()[1]));
        EXPECT_LT(scene.GetDrawRank(*scene.GetRootNode().GetChildren()[1]), scene.GetDrawRank(*middle));
        EXPECT_LT(scene.GetDrawRank(*middle), scene.GetDrawRank(*scene.GetRootNode().GetChildren()[3]));

        // A higher layer is drawn after everything of the layer 0, wherever it stands in the order
        const auto front = scene.InstantiateNode(Ref(R"(<node ref="nodes/Box" layer="3"/>)"), _loader, nullptr, 0);
        const int32_t frontRank = scene.GetDrawRank(*front);
        for (const auto& child : scene.GetRootNode().GetChildren()) {
            if (child.Get() != front.Get()) {
                EXPECT_LT(scene.GetDrawRank(*child), frontRank) << child->GetName().CStr();
            }
        }
    }

    TEST_F(SceneInstantiateTest, AComponentThatSubscribesInOnAttachedReceivesEvents) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        _manager->SetActiveScene("Main"_intern);

        const auto node = scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader);
        ASSERT_TRUE(node);
        const auto counter = node->GetComponent<SceneEventCounter>();
        ASSERT_TRUE(counter);
        EXPECT_EQ(counter->updateCount, 0);

        _manager->UpdateAll();

        EXPECT_EQ(counter->updateCount, 1);
    }

    TEST_F(SceneInstantiateTest, ANestedInstanceIsWiredAndOneThatCannotBeUsedIsLeftOutWithAnError) {
        WriteFile(_dir / "nodes" / "Crate.xml", R"(<node name="Crate"><children><node ref="nodes/Box" name="Lid"/><node ref="nodes/Missing"/></children></node>)");
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        _manager->SetActiveScene("Main"_intern);
        const LogRecorder log;

        const auto crate = scene.InstantiateNode(Ref(R"(<node ref="nodes/Crate"/>)"), _loader);

        ASSERT_TRUE(crate);
        EXPECT_EQ(ChildNames(*crate), (Vector<String>{"Lid"}));
        SceneNode& lid = Require(FindNodeBelow(*crate, "Lid"));
        EXPECT_EQ(lid.GetSourceRef(), PoolString::Intern(kBoxRef));
        _manager->UpdateAll();
        EXPECT_EQ(Require(lid.GetComponent<SceneEventCounter>()).updateCount, 1);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Main'", "nodes/Crate", "nodes/Missing"}), 1u);
    }

    TEST_F(SceneInstantiateTest, ANodeFileWithACanvasIsALiveCanvas) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const auto node = scene.InstantiateNode(Ref(R"(<node ref="nodes/Panel"/>)"), _loader);

        ASSERT_TRUE(node);
        const auto canvas = node->GetComponent<UICanvasComponent>();
        ASSERT_TRUE(canvas);
        EXPECT_EQ(&canvas->GetNode(), node.Get());
        EXPECT_EQ(canvas->_elements.size(), 2u);
    }

    TEST_F(SceneInstantiateTest, ACanvasOverrideReplacesTheWholeList) {
        const char* reference = R"(<node ref="nodes/Panel" name="Short"><components><component type="UICanvasComponent"><elements>
  <element type="UIElement" name="Only" x="1" y="2" width="3" height="4" fontSize="24">
    <components>
      <component type="UITextComponent" text="X"/>
    </components>
  </element>
</elements></component></components></node>)";
        Scene& expected = LoadExpected(reference);
        const Vector<String> expectedTexts = ComponentTexts(*expected.GetRootNode().GetChildren()[1]);
        _manager.Reset();

        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const auto node = scene.InstantiateNode(Ref(reference), _loader, nullptr, 1);

        ASSERT_TRUE(node);
        EXPECT_EQ(Require(node->GetComponent<UICanvasComponent>())._elements.size(), 1u);
        EXPECT_EQ(ComponentTexts(*node), expectedTexts);
    }

    TEST_F(SceneInstantiateTest, ABadReferenceChangesNothingAndLogsOnce) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const Vector<String> before = ChildNames(scene.GetRootNode());
        const LogRecorder log;

        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="../Box"/>)"), _loader));
        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Missing"/>)"), _loader));
        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"><components><component type="SpriteRendererComponent"/></components></node>)"), _loader));
        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Box" color="red"/>)"), _loader));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'Main'"}), 4u);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), before);
    }

    TEST_F(SceneInstantiateTest, APatchWithoutATargetIsOneWarningAndTheInstanceIsMade) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const LogRecorder log;

        const IntrusivePtr<SceneNode> node = scene.InstantiateNode(
            Ref(R"(<node ref="nodes/Box"><patch-add at-path="children[Mark]"><node name="Mark"/></patch-add><patch-remove at-path="components[type=ClickableComponent]"/></node>)"), _loader);

        ASSERT_TRUE(node);
        EXPECT_EQ(ChildNames(*node), (Vector<String>{"Mark"}));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Scene 'Main'", "nodes/Box", "components[type=ClickableComponent]"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(SceneInstantiateTest, ALogLineNamesTheSceneAndTheReference) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const LogRecorder log;

        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Missing"/>)"), _loader));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"nodes/Missing"}), 1u);
    }

    TEST_F(SceneInstantiateTest, ASceneThatIsNotInitializedGivesAnError) {
        auto scene = BECore::New<Scene>();
        const LogRecorder log;

        EXPECT_FALSE(scene->InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"not initialized"}), 1u);
    }

    TEST_F(SceneInstantiateTest, AParentOfAnotherSceneGivesAnError) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        auto other = BECore::New<Scene>();
        other->Initialize();
        SceneNode& foreign = other->GetRootNode();
        const LogRecorder log;

        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader, &foreign));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"not a node of this scene"}), 1u);
        EXPECT_EQ(ChildNames(scene.GetRootNode()), (Vector<String>{"A", "C"}));
        EXPECT_TRUE(foreign.GetChildren().empty());
    }

    TEST_F(SceneInstantiateTest, ARemovedParentGivesAnError) {
        Scene& scene = Load(SceneConfigText(kPlainNodes, kMainSceneView800x600));
        const IntrusivePtr<SceneNode> removed = scene.GetRootNode().GetChildren()[0];
        scene.GetRootNode().RemoveChild(removed.Get());
        const LogRecorder log;

        EXPECT_FALSE(scene.InstantiateNode(Ref(R"(<node ref="nodes/Box"/>)"), _loader, removed.Get()));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"not a node of this scene"}), 1u);
        EXPECT_TRUE(removed->GetChildren().empty());
    }

}  // namespace BECore::Tests
