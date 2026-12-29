// The control method `scene_find`: the nodes of the active scene by name, component and a field's value, over a scene loaded from a string.

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlFind.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kNodes = R"(
<node name="Board" layer="2"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="3" height="4"/>
  <component type="QuadRendererComponent"><color r="10" g="20" b="30" a="255"/></component>
</components><children>
  <node name="Cell"><components><component type="ClickableComponent" actionName="Pick" blocksInput="true"/></components></node>
  <node name="Other"/>
  <node name="Cell"><components><component type="ClickableComponent" actionName="Drop"/></components><children><node name="Gem"/></children></node>
</children></node>
<node name="Hud"><components><component type="ClickableComponent" actionName="Pick"/></components></node>
<node name="Two"><components>
  <component type="TransformComponent" x="5"/>
  <component type="TransformComponent" x="6"/>
</components></node>)";

        class SceneControlFindTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(kNodes);
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                RegisterSceneControl(_service, [this] { return _active; });
                RegisterSceneFindControl(_service, [this] { return _active; });
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            /// The `path` of every node `scene_find` lists for @p params, in its order
            Vector<String> Find(StringView params) {
                const ControlReply reply = Call("scene_find", params);
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                Vector<String> paths;
                for (const JsonView node : MemberOf(reply.Result(), "nodes").Items()) {
                    paths.push_back(StringOf(node, "path"));
                }
                return paths;
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;  // what the provider gives
        };

    }  // namespace

    TEST_F(SceneControlFindTest, ANameIsASubstringOfTheNodesNameComparedAsText) {
        EXPECT_EQ(Find(R"({"name":"Cell"})"), (Vector<String>{"Board/Cell", "Board/Cell[1]"}));
        EXPECT_EQ(Find(R"({"name":"e"})"), (Vector<String>{"Board/Cell", "Board/Other", "Board/Cell[1]", "Board/Cell[1]/Gem"}));
        EXPECT_EQ(Find(R"({"name":"cell"})"), Vector<String>{});
    }

    TEST_F(SceneControlFindTest, AListedNodeIsAnEntryOfSceneTreeAndAnAnswerWithNoMatchHasNoNodes) {
        const ControlReply find = Call("scene_find", R"({"component":"RectComponent"})");
        const ControlReply tree = Call("scene_tree", R"({"node":"Board","limit":1})");

        ASSERT_TRUE(find.IsOk()) << find.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(find.Result(), "nodes"), RawOf(tree.Result(), "nodes"));
        EXPECT_EQ(StringOf(find.Result(), "scene"), "Main");
        EXPECT_EQ(BoolOf(find.Result(), "truncated"), false);

        const ControlReply none = Call("scene_find", R"({"component":"SortingGroupComponent"})");
        ASSERT_TRUE(none.IsOk()) << none.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(none.Result(), "nodes"), "[]");
    }

    TEST_F(SceneControlFindTest, AComponentIsATypeNameTheNodeHolds) {
        EXPECT_EQ(Find(R"({"component":"ClickableComponent"})"), (Vector<String>{"Board/Cell", "Board/Cell[1]", "Hud"}));
        EXPECT_EQ(Find(R"({"component":"Clickable"})"), Vector<String>{});
    }

    TEST_F(SceneControlFindTest, SeveralCriteriaAllHold) {
        EXPECT_EQ(Find(R"({"name":"Cell","component":"ClickableComponent"})"), (Vector<String>{"Board/Cell", "Board/Cell[1]"}));
        EXPECT_EQ(Find(R"({"name":"Hud","component":"RectComponent"})"), Vector<String>{});
    }

    TEST_F(SceneControlFindTest, AFieldValueIsComparedByKindAndANumberOfAnyWidthIsEqual) {
        // A float field against an integer in the request, a string, a bool and an integer (the 8-bit channel of a colour)
        EXPECT_EQ(Find(R"({"component":"RectComponent","field":"width","value":3})"), Vector<String>{"Board"});
        EXPECT_EQ(Find(R"({"component":"RectComponent","field":"width","value":3.5})"), Vector<String>{});
        EXPECT_EQ(Find(R"({"component":"ClickableComponent","field":"actionName","value":"Pick"})"), (Vector<String>{"Board/Cell", "Hud"}));
        EXPECT_EQ(Find(R"({"component":"ClickableComponent","field":"blocksInput","value":true})"), Vector<String>{"Board/Cell"});
        EXPECT_EQ(Find(R"({"component":"ClickableComponent","field":"blocksInput","value":false})"), (Vector<String>{"Board/Cell[1]", "Hud"}));
        EXPECT_EQ(Find(R"({"component":"QuadRendererComponent","field":"color.r","value":10})"), Vector<String>{"Board"});
        // No coercion between kinds
        EXPECT_EQ(Find(R"({"component":"RectComponent","field":"width","value":"3"})"), Vector<String>{});
        EXPECT_EQ(Find(R"({"component":"ClickableComponent","field":"blocksInput","value":1})"), Vector<String>{});
        EXPECT_EQ(Find(R"({"component":"ClickableComponent","field":"actionName","value":true})"), Vector<String>{});
    }

    TEST_F(SceneControlFindTest, AFloatFieldIsFoundByTheDecimalThatNarrowsToIt) {
        ASSERT_TRUE(Call("scene_set", R"({"node":"Two","component":"TransformComponent","path":"x","value":0.1})").IsOk());

        EXPECT_EQ(Find(R"({"component":"TransformComponent","field":"x","value":0.1})"), Vector<String>{"Two"});
        EXPECT_EQ(Find(R"({"component":"TransformComponent","field":"x","value":0.1000001})"), Vector<String>{});
        EXPECT_EQ(Find(R"({"component":"TransformComponent","field":"x","value":1e39})"), Vector<String>{});
    }

    TEST_F(SceneControlFindTest, AnyComponentOfTheTypeMayHoldTheValueAndAPathItLacksIsNoMatch) {
        EXPECT_EQ(Find(R"({"component":"TransformComponent","field":"x","value":6})"), Vector<String>{"Two"});
        EXPECT_EQ(Find(R"({"component":"TransformComponent","field":"noSuchField","value":6})"), Vector<String>{});
        EXPECT_EQ(Find(R"({"component":"TransformComponent","field":"x","value":7})"), Vector<String>{});
    }

    TEST_F(SceneControlFindTest, TheGeneratedNodesAreSearchedLikeTheOthers) {
        SceneNode& hud = *_scene->GetRootNode().GetChildren()[1];
        const IntrusivePtr<SceneNode> made = _scene->CreateNode("Spawned"_intern, &hud);
        made->SetGenerated(true);

        EXPECT_EQ(Find(R"({"name":"Spawned"})"), Vector<String>{"Hud/Spawned"});
    }

    TEST_F(SceneControlFindTest, ARequestThatNamesNoNodeOrIsMalformedIsInvalidParams) {
        for (const StringView params :
             {R"({})", R"({"limit":3})", R"({"field":"x","value":1})", R"({"component":"TransformComponent","field":"x"})", R"({"component":"TransformComponent","value":1})",
              R"({"name":"Cell","path":"x"})", R"({"name":5})", R"({"component":"TransformComponent","field":"x","value":null})", R"({"component":"TransformComponent","field":"x[","value":1})"}) {
            const ControlReply reply = Call("scene_find", params);
            EXPECT_FALSE(reply.IsOk()) << params.data();
            EXPECT_EQ(reply.ErrorCode(), params.find("x[") != StringView::npos ? "invalid_path" : "invalid_params") << params.data();
        }
        EXPECT_NE(Call("scene_find", R"({})").ErrorMessage().find("scene_tree"), String::npos);
    }

    TEST_F(SceneControlFindTest, TheLimitCutsTheMatchesAndSaysSo) {
        const ControlReply cut = Call("scene_find", R"({"name":"e","limit":2})");
        const ControlReply whole = Call("scene_find", R"({"name":"e","limit":4})");
        const ControlReply bad = Call("scene_find", R"({"name":"e","limit":0})");

        EXPECT_EQ(MemberOf(cut.Result(), "nodes").Size(), 2u);
        EXPECT_EQ(BoolOf(cut.Result(), "truncated"), true);
        EXPECT_EQ(MemberOf(whole.Result(), "nodes").Size(), 4u);
        EXPECT_EQ(BoolOf(whole.Result(), "truncated"), false);
        EXPECT_EQ(bad.ErrorCode(), "invalid_params");
    }

    TEST_F(SceneControlFindTest, WithNoActiveSceneItIsNoScene) {
        _active = nullptr;

        EXPECT_EQ(Call("scene_find", R"({"name":"Board"})").ErrorCode(), "no_scene");
    }

}  // namespace BECore::Tests
