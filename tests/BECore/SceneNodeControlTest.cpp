// The control method that writes what a node holds itself, `scene_set_node`, over a scene loaded from a string.

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kLayeredNodes = R"(
<node name="Back"><components><component type="QuadRendererComponent"/></components></node>
<node name="Front"><components><component type="QuadRendererComponent"/></components></node>)";

        class SceneNodeControlTest : public ::testing::Test, public SubscriptionHolder {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(kLayeredNodes);
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                RegisterSceneNodeControl(_service, [this] { return _active; }, &_history);
                _active = _scene;
                Subscribe<SceneEvents::SceneNodeEditedEvent, &SceneNodeControlTest::OnEdited>(this);
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            ControlReply Call(StringView params) {
                return CallControlText(_service, 1, "scene_set_node", params);
            }

            SceneNode& Node(StringView path) {
                const auto found = FindSceneNodeByPath(_scene->GetRootNode(), path);
                return Require(found.has_value() ? *found : nullptr);
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;  // what the provider gives
            SceneEditHistory _history;
            Vector<Pair<const Scene*, const SceneNode*>> _edits;

        private:
            void OnEdited(const SceneEvents::SceneNodeEditedEvent& event) {
                _edits.push_back({event.scene, event.node});
            }
        };

    }  // namespace

    TEST_F(SceneNodeControlTest, TheLayerIsWrittenAndTheDrawOrderFollowsIt) {
        SceneNode& back = Node("Back");
        SceneNode& front = Node("Front");
        // After a draw the ranks come from the draw list, which only SetLayer() has built again
        _scene->Draw();
        const int32_t backRank = _scene->GetDrawRank(back);
        ASSERT_LT(backRank, _scene->GetDrawRank(front));

        const ControlReply reply = Call(R"({"node":"Back","layer":5})");

        EXPECT_EQ(reply.Text(), Format(R"({{"id":1,"ok":true,"result":{{"id":{},"layer":5,"node":"Back"}}}})", back.GetRuntimeId()));
        EXPECT_EQ(back.GetLayer(), 5);
        EXPECT_EQ(_scene->GetDrawRank(front), backRank);
        EXPECT_GT(_scene->GetDrawRank(back), backRank);
        EXPECT_TRUE(_edits.empty());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Set the layer of Back");
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneNodeControlTest, AnUndoBringsTheLayerAndTheDrawOrderBack) {
        SceneNode& back = Node("Back");
        SceneNode& front = Node("Front");
        _scene->Draw();
        const int32_t backRank = _scene->GetDrawRank(back);
        const int32_t frontRank = _scene->GetDrawRank(front);
        ASSERT_TRUE(Call(R"({"node":"Back","layer":5})").IsOk());
        _scene->Draw();
        ASSERT_GT(_scene->GetDrawRank(back), _scene->GetDrawRank(front));

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        _scene->Draw();

        EXPECT_EQ(back.GetLayer(), 0);
        EXPECT_EQ(_scene->GetDrawRank(back), backRank);
        EXPECT_EQ(_scene->GetDrawRank(front), frontRank);
        EXPECT_FALSE(_history.IsDirty());
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(back.GetLayer(), 5);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneNodeControlTest, TheLayerHeldAlreadyIsNoStep) {
        ASSERT_TRUE(Call(R"({"node":"Back","layer":0})").IsOk());

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_TRUE(_edits.empty());
    }

    TEST_F(SceneNodeControlTest, AGeneratedNodeIsWrittenWithNoStepAndNoMark) {
        _scene->GetRootNode().AddChild("Made"_intern);
        SceneNode& made = Node("Made");
        ASSERT_TRUE(made.IsGenerated());

        ASSERT_TRUE(Call(R"({"node":"Made","layer":3})").IsOk());

        EXPECT_EQ(made.GetLayer(), 3);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        ASSERT_EQ(_edits.size(), 1u);
        EXPECT_EQ(_edits[0].first, _scene);
        EXPECT_EQ(_edits[0].second, &made);
    }

    TEST_F(SceneNodeControlTest, ANodeNamedByItsIdIsWrittenAndAnsweredWithItsPath) {
        SceneNode& front = Node("Front");

        const ControlReply reply = Call(Format(R"({{"node":{},"layer":5}})", front.GetRuntimeId()));

        EXPECT_EQ(reply.Text(), Format(R"({{"id":1,"ok":true,"result":{{"id":{},"layer":5,"node":"Front"}}}})", front.GetRuntimeId()));
        EXPECT_EQ(front.GetLayer(), 5);
        EXPECT_EQ(Node("Back").GetLayer(), 0);
    }

    TEST_F(SceneNodeControlTest, AWriteOfAClientIsATouchOfTheNode) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");

        _service.Post(R"({"id":1,"method":"scene_set_node","params":{"node":"Back","layer":5}})", [](const String&) {}, client);
        _service.Drain();

        const ControlTouches& touches = _service.Touches();
        ASSERT_EQ(touches.Size(), 1u);
        EXPECT_EQ(touches.At(0).nodeId, Node("Back").GetRuntimeId());
        EXPECT_TRUE(touches.At(0).component.empty());
    }

    TEST_F(SceneNodeControlTest, EveryValueOfTheLayerTypeIsTaken) {
        EXPECT_TRUE(Call(R"({"node":"Back","layer":-2147483648})").IsOk());
        EXPECT_EQ(Node("Back").GetLayer(), std::numeric_limits<int32_t>::min());
        EXPECT_TRUE(Call(R"({"node":"Back","layer":2147483647})").IsOk());
        EXPECT_EQ(Node("Back").GetLayer(), std::numeric_limits<int32_t>::max());
    }

    TEST_F(SceneNodeControlTest, ARefusedRequestChangesNothing) {
        for (const StringView params :
             {StringView(R"({"node":"Back"})"), StringView(R"({"node":"Back","layer":1.5})"), StringView(R"({"node":"Back","layer":"1"})"), StringView(R"({"node":"Back","layer":true})"),
              StringView(R"({"node":"Back","layer":2147483648})"), StringView(R"({"node":"Back","layer":-2147483649})"), StringView(R"({"node":"Back","layer":18446744073709551615})"),
              StringView(R"({"layer":1})"), StringView(R"({"node":0,"layer":1})"), StringView(R"({"node":-1,"layer":1})"), StringView(R"({"node":1.5,"layer":1})"),
              StringView(R"({"node":true,"layer":1})"), StringView(R"({"node":"Back\\","layer":1})")}) {
            EXPECT_EQ(Call(params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(Call(R"({"node":"Nowhere","layer":1})").ErrorCode(), "node_not_found");
        EXPECT_EQ(Call(Format(R"({{"node":{},"layer":1}})", _scene->GetRootNode().GetRuntimeId())).ErrorCode(), "node_not_found");
        _active = nullptr;
        EXPECT_EQ(Call(R"({"node":"Back","layer":1})").ErrorCode(), "no_scene");

        EXPECT_EQ(Node("Back").GetLayer(), 0);
        EXPECT_EQ(_scene->GetRootNode().GetLayer(), 0);
        EXPECT_TRUE(_edits.empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

}  // namespace BECore::Tests
