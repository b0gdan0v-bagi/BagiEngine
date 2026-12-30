// A node replaced by an instance of its own new node file: one step of the history, the file left behind, the references that follow the node, and the
// scene as it was when something fails.

#include "NodeFileReplaceTest.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReplace.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/SceneReferenceCheckTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/NodeFileReplaceTest.gen.hpp>
#include <LuauHost/ScriptComponent.h>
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

        constexpr const char* kPinned = R"(<node name="Pinned" contentVersion="{}"><children><node name="Pin" refId="pin"/></children></node>)";

        /// Holds no reference of its own: the scene gives it one by an override
        constexpr const char* kSwitch = R"(<node name="Switch" contentVersion="{}"><components><component type="SrLinkComponent"/></components></node>)";

        /// Names a node outside itself: the text is the file's, not the scene's
        constexpr const char* kOutward = R"(<node name="Outward" contentVersion="{}"><components><component type="SrLinkComponent" target="door"/></components></node>)";

        /// The node that becomes a node file: a child, a nested instance and a reference of its own to the whole of it
        constexpr const char* kDoor = R"(<node name="Panel"><children>
  <node name="Door" refId="door"><components><component type="TransformComponent" x="1" y="2"/></components><children>
    <node name="Handle" refId="handle"><components><component type="SrLinkComponent" target="door"/></components></node>
    <node ref="nodes/Pinned" name="Badge" instanceId="badge"/>
  </children></node>
</children></node>)";

        /// References from outside kDoor to it and into it, and one that has nothing to do with it
        constexpr const char* kWires = R"(<node name="Wires"><components><component type="SrLinkComponent" target="door" link="handle"/></components></node>
<node name="Probe"><components><component type="SrProbeComponent" target="badge" soft="handle"><targets>
  <item value="door"/><item value="lamp"/><item value="badge/pin"/>
</targets></component></components></node>
<node name="Lamp" refId="lamp"><components><component type="SrLinkComponent" target="lamp"/></components></node>
<node name="Ui"><components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Button"><components><component type="NfRefPart" target="door"/></components></element>
</elements></component></components></node>)";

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
            WriteFile(_folder / "root" / "config" / "nodes" / "Pinned.xml", Format(kPinned, kContentVersion));
            WriteFile(_folder / "root" / "config" / "nodes" / "Switch.xml", Format(kSwitch, kContentVersion));
            WriteFile(_folder / "root" / "config" / "nodes" / "Outward.xml", Format(kOutward, kContentVersion));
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

        /// The scene as a Save writes it now
        String Saved() {
            Vector<String> notes;
            EXPECT_TRUE(WriteSceneToConfig(_document.GetRoot().GetPugiNode(), *_scene, &_loader, &notes));
            return _document.ToText();
        }

        /// Loads anew what the last Saved() wrote
        void Reload() {
            _history.Clear();
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            ASSERT_TRUE(_manager);
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            _history.Bind(*_scene);
        }

        template <typename TComponent>
        TComponent& Component(StringView node) {
            return Require(Node(node).GetComponent<TComponent>().Get());
        }

        NfRefPart& Part() {
            UIElement& button = *Component<UICanvasComponent>("Ui").GetRoot().children[0];
            return Require(dynamic_cast<NfRefPart*>(button.components[0].Get()));
        }

        /// Every reference of kWires names the node, or the component, at its place in the instance that stands for `Door`
        void ExpectWiresFollow() {
            SceneNode& door = Node("Door");
            ASSERT_EQ(door.GetSourceRef(), "nodes/Door"_intern);
            SceneNode& handle = Require(FindNodeBelow(door, "Handle"));
            SceneNode& badge = Require(FindNodeBelow(door, "Badge"));
            SceneNode& pin = Require(FindNodeBelow(badge, "Pin"));

            const SrLinkComponent& wires = Component<SrLinkComponent>("Wires");
            EXPECT_EQ(wires.target.Get(Node("Wires")), &door);
            EXPECT_EQ(wires.link.Get(Node("Wires")), handle.GetComponent<SrLinkComponent>().Get());

            const SrProbeComponent& probe = Component<SrProbeComponent>("Probe");
            EXPECT_EQ(probe.target.Get(Node("Probe")), &badge);
            EXPECT_EQ(probe.soft.Get(Node("Probe")), &handle);
            ASSERT_EQ(probe.targets.size(), 3u);
            EXPECT_EQ(probe.targets[0].Get(Node("Probe")), &door);
            EXPECT_EQ(probe.targets[1].GetText(), "lamp"_intern);
            EXPECT_EQ(probe.targets[1].Get(Node("Probe")), &Node("Lamp"));
            EXPECT_EQ(probe.targets[2].Get(Node("Probe")), &pin);

            EXPECT_EQ(Part().target.Get(Node("Ui")), &door);
            EXPECT_EQ(Component<SrLinkComponent>("Lamp").target.GetText(), "lamp"_intern);

            const SrLinkComponent& inside = Require(handle.GetComponent<SrLinkComponent>().Get());
            EXPECT_EQ(inside.target.GetText(), "door"_intern);
            EXPECT_EQ(inside.target.Get(handle), &door);
        }

        /// The replacement of @p node is refused with every part of @p parts in the reason, and neither the scene, the history nor a file changed
        void ExpectRefused(SceneNode& node, std::initializer_list<StringView> parts) {
            const String saved = Saved();
            const String tree = TreeOf(_scene->GetRootNode());

            const auto replaced = Replace(node, "nodes/Door");
            ASSERT_FALSE(replaced.has_value());
            for (const StringView part : parts) {
                EXPECT_NE(replaced.error().find(part.data(), 0, part.size()), String::npos) << replaced.error().c_str();
            }
            EXPECT_EQ(TreeOf(_scene->GetRootNode()), tree);
            EXPECT_EQ(Saved(), saved);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
            EXPECT_EQ(_history.GetOpenGroup(), nullptr);
            EXPECT_FALSE(PathExists(_folder / "overlay" / "config" / "nodes"));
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
        EXPECT_TRUE(instance.GetInstanceId().Empty()) << "nothing refers to the node";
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

    TEST_F(NodeFileReplaceTest, EveryReferenceFromOutsideNamesItsCounterpartInTheInstance) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWires, kDoor).c_str()));
        // A generated child is in no file, so the places among the children differ between the node and its instance
        const IntrusivePtr<SceneNode> spark = _scene->CreateNode("Spark"_intern, &Node("Door"));
        _scene->MoveNode(*spark, &Node("Door"), 0);

        const auto replaced = Replace(Node("Door"), "nodes/Door");
        ASSERT_TRUE(replaced.has_value()) << (replaced ? "" : replaced.error().c_str());

        EXPECT_FALSE((*replaced)->GetInstanceId().Empty());
        ExpectWiresFollow();
        const String file = ReadFile(OverlayFile("nodes/Door"));
        EXPECT_NE(file.find("target=\"door\""), String::npos) << file.c_str();
    }

    TEST_F(NodeFileReplaceTest, TheFollowingReferencesResolveAfterASaveAndAReload) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWires, kDoor).c_str()));
        ASSERT_TRUE(Replace(Node("Door"), "nodes/Door").has_value());
        const String instanceId = Node("Door").GetInstanceId().CStr();
        const String saved = Saved();
        EXPECT_NE(saved.find(Format("ref=\"nodes/Door\"").c_str()), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(Format("instanceId=\"{}\"", instanceId).c_str()), String::npos) << saved.c_str();

        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Reload());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        ExpectWiresFollow();
    }

    TEST_F(NodeFileReplaceTest, OneUndoGivesTheReferencesBackAndOneRedoMakesThemFollowAgain) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWires, kDoor).c_str()));
        const String before = Saved();
        ASSERT_TRUE(Replace(Node("Door"), "nodes/Door").has_value());
        const PoolString instanceId = Node("Door").GetInstanceId();
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);

        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Saved(), before);
        EXPECT_EQ(Component<SrLinkComponent>("Wires").target.Get(Node("Wires")), &Node("Door"));
        EXPECT_EQ(Part().target.GetText(), "door"_intern);

        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Node("Door").GetInstanceId(), instanceId);
        ExpectWiresFollow();
    }

    TEST_F(NodeFileReplaceTest, AnOverrideOfTheSceneOnAnInstanceFollowsAndTheInstanceStaysAReference) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Switch" name="Switch"><components><component type="SrLinkComponent" target="door"/></components></node>{})", kDoor).c_str()));

        const auto replaced = Replace(Node("Door"), "nodes/Door");
        ASSERT_TRUE(replaced.has_value()) << (replaced ? "" : replaced.error().c_str());
        EXPECT_EQ(Component<SrLinkComponent>("Switch").target.Get(Node("Switch")), *replaced);

        const String saved = Saved();
        EXPECT_NE(saved.find("ref=\"nodes/Switch\""), String::npos) << saved.c_str();
        ASSERT_NO_FATAL_FAILURE(Reload());
        EXPECT_EQ(Component<SrLinkComponent>("Switch").target.Get(Node("Switch")), &Node("Door"));
    }

    TEST_F(NodeFileReplaceTest, ALockedHolderRefusesAndAWritableOneBesideItStaysAsItWas) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWires, kDoor).c_str()));
        Node("Probe").SetEditorFlags(EditorFlags::Locked);

        ExpectRefused(Node("Door"), {"'Probe'", "SrProbeComponent", "field target", "locked"});
        EXPECT_EQ(Component<SrLinkComponent>("Wires").target.GetText(), "door"_intern);
    }

    TEST_F(NodeFileReplaceTest, AGeneratedHolderRefuses) {
        ASSERT_NO_FATAL_FAILURE(Load(kDoor));
        const IntrusivePtr<SceneNode> spawned = _scene->CreateNode("Spawned"_intern);
        spawned->AddComponent(New<SrLinkComponent>());
        spawned->GetComponent<SrLinkComponent>()->target.SetText("handle"_intern);

        ExpectRefused(Node("Door"), {"'Spawned'", "'handle'", "generated"});
    }

    TEST_F(NodeFileReplaceTest, ATextThatAnotherNodeFileHoldsRefuses) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Outward" name="Outward"/>{})", kDoor).c_str()));

        ExpectRefused(Node("Door"), {"'Outward'", "nodes/Outward"});
    }

    TEST_F(NodeFileReplaceTest, AReferenceOfANodeItselfRefuses) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node type="NfRefNode" name="Own" focus="door"/>{})", kDoor).c_str()));

        ExpectRefused(Node("Door"), {"'Own'", "field focus"});
    }

    TEST_F(NodeFileReplaceTest, AReferenceToAGeneratedNodeBelowRefuses) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Wires"><components><component type="SrLinkComponent"/></components></node>{})", kDoor).c_str()));
        const IntrusivePtr<SceneNode> spark = _scene->CreateNode("Spark"_intern, &Node("Door"));
        spark->SetRefId("spark"_intern);
        Component<SrLinkComponent>("Wires").target.SetText("spark"_intern);

        ExpectRefused(Node("Door"), {"'Wires'", "'spark'", "generated"});
    }

    TEST_F(NodeFileReplaceTest, ARefusalNamesTheNestedNodeFileThatHoldsTheText) {
        WriteFile(_folder / "root" / "config" / "nodes" / "Nest.xml",
                  Format(R"(<node name="Nest" contentVersion="{}"><children><node ref="nodes/Outward" name="Outward"/></children></node>)", kContentVersion));
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Nest" name="Nest"/>{})", kDoor).c_str()));

        ExpectRefused(Node("Door"), {"Outward'", "node file 'nodes/Outward'"});
    }

    TEST_F(NodeFileReplaceTest, ARefusalNamesTheOuterNodeFileWhenItsOverrideHoldsTheText) {
        WriteFile(
            _folder / "root" / "config" / "nodes" / "Rewired.xml",
            Format(
                R"(<node name="Rewired" contentVersion="{}"><children><node ref="nodes/Switch" name="Switch"><components><component type="SrLinkComponent" target="door"/></components></node></children></node>)",
                kContentVersion));
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Rewired" name="Rewired"/>{})", kDoor).c_str()));

        ExpectRefused(Node("Door"), {"Switch'", "node file 'nodes/Rewired'"});
    }

    TEST_F(NodeFileReplaceTest, AHolderBelowALockedNodeRefuses) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format(R"(<node name="Vault"><children><node name="Wires"><components><component type="SrLinkComponent" target="door"/></components></node></children></node>{})", kDoor).c_str()));
        Node("Vault").SetEditorFlags(EditorFlags::Locked);

        ExpectRefused(Node("Door"), {"Wires'", "below the locked node 'Vault'"});
    }

    namespace {

        constexpr const char* kLinkScript = R"lua(local S = { fields = { door = { type = "node" }, spots = { type = "nodes" } } }
return S
)lua";

        constexpr const char* kScripted = R"(<node name="Wires"><components><component type="ScriptComponent" script="nfreplace/link.luau"><values>
  <item name="door" type="node" value="door"/>
  <item name="spots" type="nodes"><items><item value="handle"/><item value="door"/></items></item>
</values></component></components></node>)";

    }  // namespace

    /// The declarations of a script are read through the engine's file system
    class NodeFileReplaceScriptTest : public NodeFileReplaceTest {
    protected:
        void SetUp() override {
            NodeFileReplaceTest::SetUp();
            WriteFile(_folder / "scripts" / "link.luau", kLinkScript);
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount("nfreplace"_intern, _folder / "scripts"));
        }

        void TearDown() override {
            CoreManager::GetFileSystem().Unmount("nfreplace"_intern);
            NodeFileReplaceTest::TearDown();
        }

        /// The names of the nodes the `door` and `spots` fields of `Wires` hold
        Vector<String> Linked() {
            const SceneNode& wires = Node("Wires");
            Vector<String> names;
            const auto note = [&](StringView text) {
                const SceneNode* const target = FindReferencedNode(wires, text);
                names.push_back(target != nullptr ? String(target->GetName().CStr()) : String("-"));
            };
            for (const ScriptFieldEntry& entry : Component<ScriptComponent>("Wires")._values.GetEntries()) {
                if (entry.items.empty()) {
                    note(StringView(entry.value));
                }
                for (const String& item : entry.items) {
                    note(StringView(item));
                }
            }
            return names;
        }
    };

    TEST_F(NodeFileReplaceScriptTest, TheNodeFieldsOfAScriptFollowAndOneUndoGivesThemBack) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kScripted, kDoor).c_str()));
        const String before = Saved();
        const Vector<String> linked{String("Door"), String("Handle"), String("Door")};
        ASSERT_EQ(Linked(), linked);

        const auto replaced = Replace(Node("Door"), "nodes/Door");
        ASSERT_TRUE(replaced.has_value()) << (replaced ? "" : replaced.error().c_str());
        EXPECT_EQ(Linked(), linked);

        EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Saved(), before);
        EXPECT_EQ(Linked(), linked);
    }

}  // namespace BECore::Tests
