// `editor_selection`: the answer over a fake Scene Editor host, and the description of a node over a scene loaded from a string. The real widget's read is in SceneEditorUndoTest.

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/SceneEditorHostProbe.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/SceneEditor/EditorSelectionControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kNodes = R"(
<node name="Board"><components><component type="TransformComponent"/><component type="RectComponent"/></components><children>
  <node name="Cell"/>
  <node name="Cell"><children><node name="Gem"/></children></node>
</children></node>)";

        SceneSelectedNode Node(uint64_t id, StringView path, StringView name, Vector<String> components = {}) {
            SceneSelectedNode node;
            node.id = id;
            node.path = String(path);
            node.name = String(name);
            node.components = std::move(components);
            return node;
        }

    }  // namespace

    class EditorSelectionControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            RegisterEditorSelectionControl(_service);
        }

        void TearDown() override {
            UnregisterEditorSelectionControl(_service);
        }

        ControlReply Call() {
            return CallControlText(_service, 1, "editor_selection");
        }

        ControlService _service;
        ProbeSceneEditorHost _host;
        SceneEditorHostHandle _handle;
    };

    TEST_F(EditorSelectionControlTest, WithoutAHostTheSelectionIsEmptyAndNoError) {
        const ControlReply reply = Call();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), R"({"count":0,"nodes":[],"scene":"","truncated":false})");
    }

    TEST_F(EditorSelectionControlTest, TheNodesComeInSelectionOrderWithThePrimaryLastAndTheSelectedUIElement) {
        _handle = SceneEditorHostRegistry::GetInstance().Register(_host);
        _host.selection.scene = "Main";
        _host.selection.count = 2;
        _host.selection.nodes.push_back(Node(4, "Board", "Board", {"TransformComponent"}));
        _host.selection.nodes.push_back(Node(9, "Board/Cell[1]", "Cell", {"RectComponent", "QuadRendererComponent"}));
        _host.selection.hasUIElement = true;
        _host.selection.uiNode = "Board/Cell[1]";
        _host.selection.uiName = "Panel";

        const ControlReply reply = Call();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), R"({"count":2,"nodes":[{"components":["TransformComponent"],"id":4,"name":"Board","path":"Board"},)"
                                        R"({"components":["RectComponent","QuadRendererComponent"],"id":9,"name":"Cell","path":"Board/Cell[1]"}],)"
                                        R"("primary":"Board/Cell[1]","scene":"Main","truncated":false,"uiElement":{"name":"Panel","node":"Board/Cell[1]"}})");
    }

    TEST_F(EditorSelectionControlTest, MoreNodesThanTheHostDescribesAreCountedAndSayTruncated) {
        _handle = SceneEditorHostRegistry::GetInstance().Register(_host);
        _host.selection.scene = "Main";
        _host.selection.count = kMaxReadSelectedNodes + 3;
        for (uint64_t id = 1; id <= kMaxReadSelectedNodes; ++id) {
            _host.selection.nodes.push_back(Node(id, "N", "N"));
        }

        const ControlReply reply = Call();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(NumberOf(reply.Result(), "count"), kMaxReadSelectedNodes + 3);
        EXPECT_EQ(MemberOf(reply.Result(), "nodes").Size(), kMaxReadSelectedNodes);
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), true);
    }

    TEST_F(EditorSelectionControlTest, ANodeNoPathNamesIsListedByItsIdAlone) {
        _handle = SceneEditorHostRegistry::GetInstance().Register(_host);
        _host.selection.scene = "Main";
        _host.selection.count = 1;
        _host.selection.nodes.push_back(Node(7, "", "Deep"));

        const ControlReply reply = Call();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), R"({"count":1,"nodes":[{"components":[],"id":7,"name":"Deep"}],"scene":"Main","truncated":false})");
    }

    TEST_F(EditorSelectionControlTest, ARegistrationThatEndedLeavesTheMethodUnknown) {
        UnregisterEditorSelectionControl(_service);

        const ControlReply reply = Call();

        EXPECT_FALSE(reply.IsOk());
        EXPECT_EQ(reply.ErrorCode(), "unknown_method");
    }

    class EditorSelectionNodeTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            const String xml = SceneConfigText(kNodes);
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            _manager->Initialize();
            _scene = &Require(_manager->GetSceneByName("Main"_intern));
        }

        void TearDown() override {
            _manager.Reset();
        }

        [[nodiscard]] SceneNode& Find(StringView path) {
            return Require(Require(FindSceneNodeByPath(_scene->GetRootNode(), path)));
        }

        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
    };

    TEST_F(EditorSelectionNodeTest, ANodeIsDescribedByTheIdPathNameAndComponentTypesOfTheScene) {
        const SceneSelectedNode board = DescribeSelectedNode(Find("Board"));
        EXPECT_EQ(board.id, Find("Board").GetRuntimeId());
        EXPECT_EQ(board.path, "Board");
        EXPECT_EQ(board.name, "Board");
        ASSERT_EQ(board.components.size(), 2u);
        EXPECT_EQ(board.components[0], "TransformComponent");
        EXPECT_EQ(board.components[1], "RectComponent");
    }

    TEST_F(EditorSelectionNodeTest, NamesakesAreToldApartAsScenePathsDo) {
        EXPECT_EQ(DescribeSelectedNode(Find("Board/Cell")).path, "Board/Cell");
        EXPECT_EQ(DescribeSelectedNode(Find("Board/Cell[1]")).path, "Board/Cell[1]");
        EXPECT_EQ(DescribeSelectedNode(Find("Board/Cell[1]/Gem")).path, "Board/Cell[1]/Gem");
    }

    TEST_F(EditorSelectionNodeTest, TheRootAndANodeBeyondThePathLimitsHaveNoPath) {
        EXPECT_TRUE(DescribeSelectedNode(_scene->GetRootNode()).path.empty());

        SceneNode* parent = &_scene->GetRootNode();
        for (size_t depth = 0; depth <= SceneNodePathLimits::kMaxSegments; ++depth) {
            parent = _scene->CreateNode("n"_intern, parent).Get();
        }
        const SceneSelectedNode deep = DescribeSelectedNode(*parent);
        EXPECT_TRUE(deep.path.empty());
        EXPECT_EQ(deep.id, parent->GetRuntimeId());
    }

}  // namespace BECore::Tests
