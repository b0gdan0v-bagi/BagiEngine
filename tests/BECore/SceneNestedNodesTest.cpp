#include "SceneNestedNodesTest.h"

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/SceneEventsTest.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Generated/SceneNestedNodesTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Root holds Left and Right; Left holds Inner (layer 3, with a counter and a transform) and Last; Inner holds Deep
        constexpr const char* kNestedScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Left"><components>
      <component type="SceneEventCounter"/>
    </components><children>
      <node name="Inner" layer="3"><components>
        <component type="TransformComponent" x="5" y="6"/>
        <component type="RectComponent" width="7" height="8"/>
        <component type="SceneEventCounter"/>
      </components><children>
        <node name="Deep"/>
      </children></node>
      <node name="Last"/>
    </children></node>
    <node name="Right"/>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr int32_t kInnerLayer = 3;

        constexpr const char* kProbedNode = R"(
<node name="Holder"><components>
  <component type="AttachProbe"/>
</components><children>
  <node name="One"><components><component type="AttachProbe"/></components></node>
  <node name="Two"><components><component type="AttachProbe"/></components></node>
  <node name="Three"><components><component type="AttachProbe"/></components></node>
</children></node>)";

        IntrusivePtr<SceneNode> LoadProbedNode() {
            pugi::xml_document document;
            EXPECT_TRUE(document.load_string(kProbedNode));
            return DeserializeNode(document.document_element(), "probed node");
        }

        AttachProbe& ProbeOf(const SceneNode& node) {
            return *node.GetComponent<AttachProbe>();
        }

    }  // namespace

    void AttachProbe::OnAttached() {
        ++attaches;
        if (onAttach) {
            onAttach();
        }
    }

    /// Nested `<children>` in the scene file: loading and the wiring of the nested nodes (the save is in SceneEditorSaveTest)
    class SceneNestedNodesTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            _manager.Reset();
        }

        Scene& Load() {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(kNestedScene));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            EXPECT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            return *_manager->GetSceneByName("Main"_intern);
        }

        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneNestedNodesTest, LoadingBuildsTheTreeInFileOrder) {
        Scene& scene = Load();

        EXPECT_EQ(TreeOf(scene.GetRootNode()), "Left Inner. Deep.. Last. Right");
        SceneNode* inner = FindNodeBelow(scene.GetRootNode(), "Inner");
        ASSERT_NE(inner, nullptr);
        EXPECT_EQ(inner->GetLayer(), kInnerLayer);
        EXPECT_EQ(inner->GetParent()->GetName(), "Left"_intern);
        EXPECT_EQ(Require(FindNodeBelow(scene.GetRootNode(), "Deep")).GetParent(), inner);
        EXPECT_EQ(Require(FindNodeBelow(scene.GetRootNode(), "Left")).GetParent(), &scene.GetRootNode());
    }

    TEST_F(SceneNestedNodesTest, EveryNestedNodeIsWiredLikeATopLevelOne) {
        Scene& scene = Load();

        SceneNode* inner = FindNodeBelow(scene.GetRootNode(), "Inner");
        SceneNode* deep = FindNodeBelow(scene.GetRootNode(), "Deep");
        ASSERT_NE(inner, nullptr);
        ASSERT_NE(deep, nullptr);
        EXPECT_TRUE(scene.MoveNode(*inner, nullptr));
        EXPECT_TRUE(scene.MoveNode(*deep, nullptr));
        for (const auto& component : inner->GetComponents()) {
            EXPECT_EQ(&component->GetNode(), inner);
            EXPECT_EQ(&component->GetScene(), &scene);
        }
    }

    TEST_F(SceneNestedNodesTest, OnAttachedRunsOnceForANestedComponent) {
        Scene& scene = Load();
        const auto top = Require(FindNodeBelow(scene.GetRootNode(), "Left")).GetComponent<SceneEventCounter>();
        const auto nested = Require(FindNodeBelow(scene.GetRootNode(), "Inner")).GetComponent<SceneEventCounter>();
        ASSERT_TRUE(top);
        ASSERT_TRUE(nested);

        // The counter subscribes in OnAttached: a second OnAttached would count an update twice
        _manager->UpdateAll();

        EXPECT_EQ(top->updateCount, 1);
        EXPECT_EQ(nested->updateCount, 1);
    }

    TEST_F(SceneNestedNodesTest, AChildInsertedAheadWhileAttachingLeavesEveryChildAttachedOnce) {
        Scene& scene = Load();
        const IntrusivePtr<SceneNode> holder = LoadProbedNode();
        const IntrusivePtr<SceneNode> front = New<SceneNode>();
        front->AppendLoadedComponent(New<AttachProbe>());
        ProbeOf(*holder).onAttach = [&scene, &holder, &front] { EXPECT_TRUE(scene.InsertNode(front, holder.Get(), 0)); };

        ASSERT_TRUE(scene.InsertNode(holder));

        ASSERT_EQ(holder->GetChildren().size(), 4u);
        for (const auto& child : holder->GetChildren()) {
            EXPECT_EQ(ProbeOf(*child).attaches, 1) << child->GetName().CStr();
        }
    }

    TEST_F(SceneNestedNodesTest, ChildrenRemovedAndPutBackWhileAttachingLeaveTheOthersAttachedOnce) {
        Scene& scene = Load();
        const IntrusivePtr<SceneNode> holder = LoadProbedNode();
        const IntrusivePtr<SceneNode> one = holder->GetChildren()[0];
        const IntrusivePtr<SceneNode> two = holder->GetChildren()[1];
        const IntrusivePtr<SceneNode> three = holder->GetChildren()[2];
        // The last child leaves before its turn and comes back wired; then the second takes the first, attached already, from in front of itself
        ProbeOf(*holder).onAttach = [&scene, &holder, &three] {
            holder->RemoveChild(three.Get());
            EXPECT_TRUE(scene.InsertNode(three, holder.Get(), 0));
        };
        ProbeOf(*two).onAttach = [&holder, &one] { holder->RemoveChild(one.Get()); };

        ASSERT_TRUE(scene.InsertNode(holder));

        EXPECT_EQ(ProbeOf(*one).attaches, 1);
        EXPECT_EQ(ProbeOf(*two).attaches, 1);
        EXPECT_EQ(ProbeOf(*three).attaches, 1);
    }

    TEST_F(SceneNestedNodesTest, TheDrawOrderFollowsTheTree) {
        Scene& scene = Load();
        const SceneNode& left = Require(FindNodeBelow(scene.GetRootNode(), "Left"));
        const SceneNode& last = Require(FindNodeBelow(scene.GetRootNode(), "Last"));
        const SceneNode& right = Require(FindNodeBelow(scene.GetRootNode(), "Right"));
        const SceneNode& inner = Require(FindNodeBelow(scene.GetRootNode(), "Inner"));

        // Layer 0 in tree order, the node on layer 3 after all of them
        EXPECT_LT(scene.GetDrawRank(left), scene.GetDrawRank(last));
        EXPECT_LT(scene.GetDrawRank(last), scene.GetDrawRank(right));
        EXPECT_GT(scene.GetDrawRank(inner), scene.GetDrawRank(right));
    }

}  // namespace BECore::Tests
