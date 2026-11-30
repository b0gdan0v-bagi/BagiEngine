// A removed node or component put back from its snapshot, and the two ways into a scene it uses (Edit/SceneSnapshot, Scene::InsertNode, SceneNode::InsertComponent).

#include <BECore/ComponentEditStateTest.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/SceneEventsTest.h>
#include <BECore/SceneGeneratedNodesTypes.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSnapshotScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="A"/>
    <node name="B" layer="3"><components>
      <component type="TransformComponent" x="1" y="2" width="3" height="4"/>
      <component type="SceneEventCounter" enabled="false"/>
      <component type="GeneratingTestComponent" count="2"/>
    </components><children>
      <node name="B1" layer="-1"><children><node name="B1a"><components><component type="SceneEventCounter"/></components></node></children></node>
      <node name="B2"/>
    </children></node>
    <node name="C"><components><component type="SceneEventCounter"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class SceneNodeSnapshotTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kSnapshotScene));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
        }

        void TearDown() override {
            _manager.Reset();
        }

        SceneNode& Node(const char* name) {
            SceneNode* node = FindNodeBelow(_scene->GetRootNode(), name);
            EXPECT_NE(node, nullptr) << name;
            return Require(node);
        }

        /// Every node of the scene with all its fields: what a save writes, and the fields it leaves out
        String Written() const {
            pugi::xml_document document;
            pugi::xml_node nodes = document.append_child("nodes");
            for (const auto& child : _scene->GetRootNode().GetChildren()) {
                AppendNodeElement(nodes, *child, NodeWriteOptions{.skipGenerated = true, .keepUnsavedFields = true});
            }
            return XmlText(nodes);
        }

        /// Every node of the scene as "name:id:flags:generated:sourceRef", the generated ones left out
        String Identities() const {
            String out;
            const auto append = [&out](const auto& self, const SceneNode& node) -> void {
                for (const auto& child : node.GetChildren()) {
                    if (!child->IsGenerated()) {
                        out += "{}:{}:{}:{} "_format(child->GetName().CStr(), child->GetRuntimeId(), static_cast<int32_t>(child->GetEditorFlags()), child->GetSourceRef().CStr());
                        self(self, *child);
                    }
                }
            };
            append(append, _scene->GetRootNode());
            return out;
        }

        void Remove(SceneNode& node) {
            Require(node.GetParent()).RemoveChild(&node);
        }

        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
    };

    TEST_F(SceneNodeSnapshotTest, ARemovedSubtreeComesBackAsItWas) {
        SceneNode& b = Node("B");
        b.SetSourceRef("nodes/Box"_intern);
        b.SetEditorFlags(EditorFlags::Locked);
        Node("B1a").SetEditorFlags(EditorFlags::Hidden | EditorFlags::Locked);
        Node("B2").SetSourceRef("nodes/Leaf"_intern);
        const String written = Written();
        const String identities = Identities();
        const NodeSnapshot snapshot = NodeSnapshot::Of(b);
        Remove(b);

        const SceneNode* const restored = snapshot.Restore(*_scene);

        ASSERT_NE(restored, nullptr);
        EXPECT_EQ(restored, &Node("B"));
        EXPECT_EQ(Written(), written);
        EXPECT_EQ(Identities(), identities);
        EXPECT_FALSE(restored->IsGenerated());
    }

    TEST_F(SceneNodeSnapshotTest, WhatAComponentMadeIsMadeAgainAndNotDoubled) {
        const String tree = TreeOf(_scene->GetRootNode());
        const NodeSnapshot snapshot = NodeSnapshot::Of(Node("B"));
        Remove(Node("B"));

        ASSERT_NE(snapshot.Restore(*_scene), nullptr);

        EXPECT_EQ(TreeOf(_scene->GetRootNode()), tree);
        EXPECT_TRUE(Node("Part0").IsGenerated());
        EXPECT_FALSE(Node("B2").IsGenerated());
    }

    TEST_F(SceneNodeSnapshotTest, AGeneratedNodeThatWasRemovedStaysGenerated) {
        const IntrusivePtr<SceneNode> spawned = _scene->CreateNode("Spawned"_intern, &Node("A"));
        const uint64_t id = spawned->GetRuntimeId();
        const NodeSnapshot snapshot = NodeSnapshot::Of(*spawned);
        Remove(*spawned);

        const SceneNode* const restored = snapshot.Restore(*_scene);

        ASSERT_NE(restored, nullptr);
        EXPECT_TRUE(restored->IsGenerated());
        EXPECT_EQ(restored->GetRuntimeId(), id);
    }

    TEST_F(SceneNodeSnapshotTest, ARestoredNodeUpdatesAndDrawsInItsPlaceAgain) {
        _manager->UpdateAll();
        const size_t updaters = _scene->GetUpdaterCount(SceneUpdateKind::Frame);
        const int32_t rank = _scene->GetDrawRank(Node("B1a"));
        const NodeSnapshot snapshot = NodeSnapshot::Of(Node("B"));
        Remove(Node("B"));
        _scene->Draw();

        ASSERT_NE(snapshot.Restore(*_scene), nullptr);
        _manager->UpdateAll();
        _scene->Draw();

        EXPECT_EQ(_scene->GetUpdaterCount(SceneUpdateKind::Frame), updaters);
        EXPECT_EQ(_scene->GetDrawRank(Node("B1a")), rank);
        const auto counter = Node("B1a").GetComponent<SceneEventCounter>();
        EXPECT_EQ(Require(counter).updateCount, 1);
        // Both on layer 0: the restored one is ahead of C in the tree again
        EXPECT_LT(Require(counter).drawIndex, Require(Node("C").GetComponent<SceneEventCounter>()).drawIndex);
    }

    TEST_F(SceneNodeSnapshotTest, ARestoreWithoutItsParentOrOverTheLiveNodeIsRefused) {
        const NodeSnapshot child = NodeSnapshot::Of(Node("B1"));
        EXPECT_EQ(child.Restore(*_scene), nullptr) << "the node is still there";
        Remove(Node("B"));
        const String tree = TreeOf(_scene->GetRootNode());

        EXPECT_EQ(child.Restore(*_scene), nullptr) << "the parent is gone";
        EXPECT_EQ(NodeSnapshot{}.Restore(*_scene), nullptr);
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), tree);
    }

    TEST_F(SceneNodeSnapshotTest, ARemovedComponentComesBackAtItsIndex) {
        SceneNode& b = Node("B");
        const Vector<String> texts = ComponentTexts(b);
        const ComponentSnapshot snapshot = ComponentSnapshot::Of(Require(b.GetComponent("SceneEventCounter")));
        b.RemoveComponent("SceneEventCounter"_intern);
        _scene->Draw();

        const IComponent* const restored = snapshot.Restore(*_scene);

        ASSERT_NE(restored, nullptr);
        EXPECT_EQ(ComponentTexts(b), texts);
        EXPECT_EQ(&restored->GetNode(), &b);
        EXPECT_FALSE(_scene->IsDrawListValid());
        EXPECT_EQ(snapshot.Restore(*_scene), nullptr) << "the node holds the type";
        EXPECT_EQ(ComponentTexts(b), texts);
    }

    TEST_F(SceneNodeSnapshotTest, AnEmptiedListAndAnUnsetOptionalDoNotComeBackAsTheirDefaults) {
        const IntrusivePtr<EditProbeComponent> probe = New<EditProbeComponent>();
        Node("A").AddComponent(probe);
        probe->values.clear();
        probe->set.reset();
        const ComponentSnapshot component = ComponentSnapshot::Of(*probe);
        const NodeSnapshot node = NodeSnapshot::Of(Node("A"));
        const Vector<String> texts = ComponentTexts(Node("A"));

        Node("A").RemoveComponent("EditProbeComponent"_intern);
        ASSERT_NE(component.Restore(*_scene), nullptr);
        EXPECT_EQ(ComponentTexts(Node("A")), texts);

        Remove(Node("A"));
        ASSERT_NE(node.Restore(*_scene), nullptr);
        EXPECT_EQ(ComponentTexts(Node("A")), texts);
        const auto restored = Node("A").GetComponent<EditProbeComponent>();
        EXPECT_TRUE(Require(restored).values.empty());
        EXPECT_FALSE(Require(restored).set.has_value());
    }

    TEST_F(SceneNodeSnapshotTest, OnlyANodeThatWasNeverInASceneIsInserted) {
        const IntrusivePtr<SceneNode> removed(&Node("C"));
        Remove(*removed);
        const String tree = TreeOf(_scene->GetRootNode());

        EXPECT_FALSE(_scene->InsertNode(removed));
        EXPECT_FALSE(_scene->InsertNode(IntrusivePtr<SceneNode>(&Node("B2"))));
        EXPECT_FALSE(_scene->InsertNode(IntrusivePtr<SceneNode>(&_scene->GetRootNode())));
        EXPECT_FALSE(_scene->InsertNode(New<SceneNode>(), removed.Get()));
        EXPECT_EQ(TreeOf(_scene->GetRootNode()), tree);

        EXPECT_TRUE(_scene->InsertNode(New<SceneNode>(), &Node("B"), 0));
        EXPECT_EQ(Node("B").GetChildren().front()->GetParent(), &Node("B"));
    }

}  // namespace BECore::Tests
