// A node replaced by an instance of its own new node file: one step of the history, the file left behind, and the scene as it was when something fails.

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReplace.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScene = R"(<node name="Before"/>
<node name="Panel"><children>
  <node name="Hud" layer="2"><components>
    <component type="TransformComponent" x="10" y="20"/>
    <component type="RectComponent" width="30" height="40"/>
  </components><children>
    <node name="Lid"><components><component type="TransformComponent" x="1" y="2"/></components></node>
  </children></node>
  <node name="Last"/>
</children></node>
<node name="After"/>)";

        constexpr const char* kHolder = R"(<node name="Holder"><children>
  <node ref="nodes/Badge" name="Badge"><components><component type="TransformComponent" x="9"/></components></node>
</children></node>)";

        constexpr const char* kBadge = R"(<node name="Badge" contentVersion="{}"><components><component type="TransformComponent" x="1" y="2"/></components></node>)";

    }  // namespace

    class NodeFileReplaceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineNodeFileReplaceTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "nodes" / "Badge.xml", Format(kBadge, kContentVersion));
            _fileSystem.AddContentRoot(_folder / "root");
            ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay"));
            _fileSystem.Initialize();
            _loader = MakeFileSystemNodeLoader(_fileSystem);
        }

        void TearDown() override {
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        /// The scene `Main` holds @p nodesXml. Use through ASSERT_NO_FATAL_FAILURE
        void Load(StringView nodesXml) {
            ASSERT_TRUE(_document.LoadFromString(SceneConfigText(nodesXml)));
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            ASSERT_TRUE(_manager);
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            _history.Bind(*_scene);
        }

        SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(_scene->GetRootNode(), name));
        }

        Path OverlayFile(StringView ref) const {
            return _folder / "overlay" / "config" / Format("{}.xml", ref);
        }

        std::expected<SceneNode*, String> Replace(SceneNode& node, StringView ref) {
            return ReplaceNodeByNodeFile(_history, *_scene, node, PoolString::Intern(ref), _fileSystem, _loader);
        }

        Path _folder;
        FileSystem _fileSystem;
        NodeFileLoader _loader;
        XmlDocument _document;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        SceneEditHistory _history;
    };

    TEST_F(NodeFileReplaceTest, TheNodeIsReplacedAtItsPlaceByAnInstanceThatHoldsItsData) {
        ASSERT_NO_FATAL_FAILURE(Load(kScene));
        const IntrusivePtr<SceneNode> old(&Node("Hud"));
        const SceneNode* const panel = old->GetParent();
        const String before = TreeOf(_scene->GetRootNode());

        const auto replaced = Replace(*old, "nodes/Hud");
        ASSERT_TRUE(replaced.has_value()) << (replaced ? "" : replaced.error().c_str());
        SceneNode& instance = **replaced;

        EXPECT_EQ(TreeOf(_scene->GetRootNode()), before);
        EXPECT_EQ(instance.GetParent(), panel);
        EXPECT_EQ(panel->GetChildren()[0].Get(), &instance);
        EXPECT_EQ(instance.GetSourceRef(), "nodes/Hud"_intern);
        EXPECT_FALSE(instance.IsGenerated());
        EXPECT_TRUE(HoldsSameData(*old, instance));
        EXPECT_EQ(old->TryGetScene(), nullptr);
        EXPECT_TRUE(PathExists(OverlayFile("nodes/Hud")));
    }

    TEST_F(NodeFileReplaceTest, OneUndoGivesTheNodeBackAndOneRedoTheInstance) {
        ASSERT_NO_FATAL_FAILURE(Load(kScene));
        SceneNode& old = Node("Hud");
        const Vector<String> components = ComponentTexts(old);
        const auto replaced = Replace(old, "nodes/Hud");
        ASSERT_TRUE(replaced.has_value()) << (replaced ? "" : replaced.error().c_str());

        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "New node file nodes/Hud");

        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        const SceneNode& back = Node("Hud");
        EXPECT_TRUE(back.GetSourceRef().Empty());
        EXPECT_EQ(back.GetLayer(), 2);
        EXPECT_EQ(ComponentTexts(back), components);
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), "Before Panel Hud. Lid.. Last. After");
        EXPECT_TRUE(PathExists(OverlayFile("nodes/Hud")));

        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Node("Hud").GetSourceRef(), "nodes/Hud"_intern);
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), "Before Panel Hud. Lid.. Last. After");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
    }

    TEST_F(NodeFileReplaceTest, ASaveWritesTheReferenceAndTheFileStays) {
        ASSERT_NO_FATAL_FAILURE(Load(kScene));
        ASSERT_TRUE(Replace(Node("Hud"), "nodes/Hud").has_value());

        Vector<String> notes;
        ASSERT_TRUE(WriteSceneToConfig(_document.GetRoot().GetPugiNode(), *_scene, &_loader, &notes));
        EXPECT_TRUE(notes.empty());
        const pugi::xml_node hud = _document.GetRoot().GetPugiNode().child("scenes").child("scene").child("nodes").find_child_by_attribute("node", "name", "Panel").child("children").child("node");
        EXPECT_STREQ(hud.attribute("ref").as_string(), "nodes/Hud");

        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(PathExists(OverlayFile("nodes/Hud")));
    }

    TEST_F(NodeFileReplaceTest, AnInstanceBelowTheNodeKeepsItsReferenceAndOverrideInTheFileAndTheScene) {
        ASSERT_NO_FATAL_FAILURE(Load(kHolder));
        const auto replaced = Replace(Node("Holder"), "nodes/Holder");
        ASSERT_TRUE(replaced.has_value()) << (replaced ? "" : replaced.error().c_str());

        const String text = ReadFile(OverlayFile("nodes/Holder"));
        EXPECT_NE(text.find("ref=\"nodes/Badge\""), String::npos) << text.c_str();
        EXPECT_NE(text.find("x=\"9\""), String::npos) << text.c_str();
        const SceneNode& badge = Require(FindNodeBelow(**replaced, "Badge"));
        EXPECT_EQ(badge.GetSourceRef(), "nodes/Badge"_intern);
        EXPECT_FLOAT_EQ(Require(badge.FindTransform()).GetPosition2D().x, 9.0f);
    }

    TEST_F(NodeFileReplaceTest, AnOpenGroupRefusesTheStepWithNoChangeAndNoFile) {
        ASSERT_NO_FATAL_FAILURE(Load(kScene));
        const String before = TreeOf(_scene->GetRootNode());
        _history.BeginGroup(*_scene, "A client's edits", 7);

        const auto replaced = Replace(Node("Hud"), "nodes/Hud");
        ASSERT_FALSE(replaced.has_value());
        EXPECT_NE(replaced.error().find("group"), String::npos) << replaced.error().c_str();
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), before);
        EXPECT_TRUE(Node("Hud").GetSourceRef().Empty());
        EXPECT_FALSE(PathExists(OverlayFile("nodes/Hud")));
        EXPECT_EQ(_history.GetOpenGroup()->commands.size(), 0u);
    }

    TEST_F(NodeFileReplaceTest, ARefusedNodeOrRefChangesNothingAndWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(kScene));
        const String before = TreeOf(_scene->GetRootNode());

        EXPECT_FALSE(Replace(_scene->GetRootNode(), "nodes/Root").has_value());
        EXPECT_FALSE(Replace(Node("Hud"), "nodes/Badge").has_value());
        EXPECT_FALSE(Replace(Node("Hud"), "../Hud").has_value());
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), before);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(PathExists(_folder / "overlay" / "config" / "nodes"));
    }

    TEST_F(NodeFileReplaceTest, AnInstanceThatCannotBeMadeRemovesTheFileAgainAndLeavesTheSceneAsItWas) {
        ASSERT_NO_FATAL_FAILURE(Load(kScene));
        const String before = TreeOf(_scene->GetRootNode());
        SceneNode& old = Node("Hud");
        // Reads every file but the new one: the failure comes after the file is written
        const auto failing = [this](StringView ref, pugi::xml_document& out, String& error) {
            if (ref == "nodes/Hud") {
                error = "the file cannot be read";
                return false;
            }
            return _loader(ref, out, error);
        };

        const auto replaced = ReplaceNodeByNodeFile(_history, *_scene, old, "nodes/Hud"_intern, _fileSystem, failing);
        ASSERT_FALSE(replaced.has_value());
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), before);
        EXPECT_EQ(&Node("Hud"), &old);
        EXPECT_FALSE(PathExists(OverlayFile("nodes/Hud")));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(_history.GetOpenGroup(), nullptr);
    }

}  // namespace BECore::Tests
