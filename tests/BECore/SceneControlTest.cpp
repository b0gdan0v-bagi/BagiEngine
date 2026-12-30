// The control methods that reach the nodes of a scene by path or id: `scene_tree`, `scene_get` and `scene_set`, over a scene loaded from a string.

#include "SceneControlTest.h"

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/AudioTestSupport.h>
#include <BECore/ComponentEnabledTest.h>
#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestText.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Namesakes, names that need escapes, a node with no name, a component listed twice by the file and a component of nested fields
        constexpr StringView kNodes = R"(
<node name="Board" layer="2"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="3" height="4"/>
  <component type="QuadRendererComponent"><color r="10" g="20" b="30" a="255"/></component>
</components><children>
  <node name="Cell"/>
  <node name="Other"/>
  <node name="Cell" layer="-1"><children><node name="Gem"/></children></node>
</children></node>
<node name="a/b"><children><node name="c[1]"/><node name="back\slash"/><node name="c[1]"/></children></node>
<node name=""><children><node name="Under"/></children></node>
<node name="Two"><components>
  <component type="TransformComponent" x="5"/>
  <component type="TransformComponent" x="6"/>
</components></node>)";

        class SceneControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                Load(kNodes);
            }

            /// The scene `Main` of @p nodes, given to the registered methods
            void Load(StringView nodes, StringView sceneAttributes = {}) {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(nodes, sceneAttributes);
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                RegisterSceneControl(_service, [this] { return _active; }, {}, &_history);
                _active = _scene;
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            /// The request of `scene_get` for @p node and @p component; @p rest is more members, with the leading comma
            ControlReply Get(StringView node, StringView component, StringView rest = {}) {
                String params;
                JsonWriter writer(params);
                writer.BeginObject();
                writer.Member("node", node);
                writer.Member("component", component);
                writer.EndObject();
                params.pop_back();
                params.append(rest.data(), rest.size());
                params.push_back('}');
                return Call("scene_get", params);
            }

            /// The request of @p method for the node with @p id; @p rest is more members, with the leading comma
            ControlReply CallById(StringView method, uint64_t id, StringView rest = {}) {
                return Call(method, Format(R"({{"node":{}{}}})", id, rest));
            }

            /// The `path` of every node `scene_tree` lists for @p params, in its order
            Vector<String> TreePaths(StringView params = {}) {
                const ControlReply reply = Call("scene_tree", params);
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                Vector<String> paths;
                for (const JsonView node : MemberOf(reply.Result(), "nodes").Items()) {
                    paths.push_back(StringOf(node, "path"));
                }
                return paths;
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
        };

    }  // namespace

    TEST_F(SceneControlTest, TheTreeListsEveryNodeDepthFirstWithItsLayerAndComponents) {
        const ControlReply reply = Call("scene_tree");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(reply.Result(), "scene"), "Main");
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), false);
        EXPECT_EQ(TreePaths(), (Vector<String>{"Board", "Board/Cell", "Board/Other", "Board/Cell[1]", "Board/Cell[1]/Gem", R"(a\/b)", R"(a\/b/c\[1])", R"(a\/b/back\\slash)", R"(a\/b/c\[1][1])", "",
                                               "/Under", "Two"}));
        const auto nodes = MemberOf(reply.Result(), "nodes").Items();
        ASSERT_TRUE(nodes.begin() != nodes.end());
        const JsonView first = *nodes.begin();
        EXPECT_EQ(StringOf(first, "name"), "Board");
        EXPECT_EQ(IntOf(first, "layer"), 2);
        EXPECT_EQ(RawOf(first, "components"), R"(["TransformComponent","RectComponent","QuadRendererComponent"])");
    }

    TEST_F(SceneControlTest, TheTreeAnswersTheSizeOfTheViewOfASceneThatHasOne) {
        EXPECT_TRUE(RawOf(Call("scene_tree").Result(), "view").empty());

        Load(kNodes, R"(viewWidth="840" viewHeight="600")");

        EXPECT_EQ(RawOf(Call("scene_tree").Result(), "view"), R"({"height":600.0,"width":840.0})");
    }

    TEST_F(SceneControlTest, EveryPathAndIdOfTheTreeNamesItsNode) {
        const Vector<String> paths = TreePaths();
        const ControlReply tree = Call("scene_tree");
        Vector<uint64_t> ids;
        for (const JsonView node : MemberOf(tree.Result(), "nodes").Items()) {
            ids.push_back(MemberOf(node, "id").AsUint64().value_or(0));
        }

        // The tree is listed depth first: the same walk of the scene gives the node each path has to name
        Vector<const SceneNode*> nodes;
        const auto collect = [&nodes](const auto& self, const SceneNode& node) -> void {
            for (const auto& child : node.GetChildren()) {
                nodes.push_back(child.Get());
                self(self, *child);
            }
        };
        collect(collect, _scene->GetRootNode());
        ASSERT_EQ(paths.size(), nodes.size());
        ASSERT_EQ(ids.size(), nodes.size());
        for (size_t i = 0; i < paths.size(); ++i) {
            EXPECT_EQ(&Node(paths[i]), nodes[i]) << paths[i].c_str();
            EXPECT_EQ(ids[i], nodes[i]->GetRuntimeId()) << paths[i].c_str();
        }
    }

    TEST_F(SceneControlTest, ANodeNarrowsTheTreeToItAndItsDescendantsWithFullPaths) {
        // `[0]` names the first namesake, which the listing writes without it
        EXPECT_EQ(TreePaths(R"({"node":"Board[0]/Cell[1]"})"), (Vector<String>{"Board/Cell[1]", "Board/Cell[1]/Gem"}));
    }

    TEST_F(SceneControlTest, TheLimitCutsTheTreeAndSaysSo) {
        const ControlReply cut = Call("scene_tree", R"({"limit":3})");
        const ControlReply whole = Call("scene_tree", R"({"node":"Board","limit":5})");

        EXPECT_EQ(MemberOf(cut.Result(), "nodes").Size(), 3u);
        EXPECT_EQ(BoolOf(cut.Result(), "truncated"), true);
        EXPECT_EQ(MemberOf(whole.Result(), "nodes").Size(), 5u);
        EXPECT_EQ(BoolOf(whole.Result(), "truncated"), false);
    }

    TEST_F(SceneControlTest, ANodeNoPathCanReadBackIsLeftOutAndTheTreeIsTruncated) {
        SceneNode* parent = &Node("Two");
        for (size_t depth = 1; depth <= SceneNodePathLimits::kMaxSegments; ++depth) {
            parent = _scene->CreateNode("d"_intern, parent).Get();
        }

        const ControlReply reply = Call("scene_tree", R"({"node":"Two"})");

        EXPECT_EQ(MemberOf(reply.Result(), "nodes").Size(), SceneNodePathLimits::kMaxSegments);
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), true);
    }

    TEST_F(SceneControlTest, GetReadsAllFieldsOrOneByItsPath) {
        const ControlReply all = Get("Board", "QuadRendererComponent");
        const ControlReply nested = Get("Board", "QuadRendererComponent", R"(,"path":"color.g")");

        ASSERT_TRUE(all.IsOk()) << all.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(all.Result(), "node"), "Board");
        EXPECT_EQ(StringOf(all.Result(), "component"), "QuadRendererComponent");
        EXPECT_EQ(IntOf(MemberOf(MemberOf(all.Result(), "fields"), "color"), "g"), 20);
        EXPECT_EQ(nested.Text(), Format(R"({{"id":1,"ok":true,"result":{{"component":"QuadRendererComponent","id":{},"node":"Board","path":"color.g","value":20}}}})", Node("Board").GetRuntimeId()));
    }

    TEST_F(SceneControlTest, ARequestByIdIsAnsweredAsTheOneByPath) {
        const uint64_t id = Node("Board").GetRuntimeId();
        constexpr StringView kQuad = R"(,"component":"QuadRendererComponent")";
        constexpr StringView kGreen = R"(,"component":"QuadRendererComponent","path":"color.g")";

        const ControlReply tree = CallById("scene_tree", id);
        const ControlReply all = CallById("scene_get", id, kQuad);
        const ControlReply one = CallById("scene_get", id, kGreen);

        ASSERT_TRUE(all.IsOk()) << all.ErrorMessage().c_str();
        EXPECT_EQ(MemberOf(all.Result(), "id").AsUint64(), id);
        EXPECT_EQ(StringOf(all.Result(), "node"), "Board");
        EXPECT_EQ(tree.Text(), Call("scene_tree", R"({"node":"Board"})").Text());
        EXPECT_EQ(all.Text(), Get("Board", "QuadRendererComponent").Text());
        EXPECT_EQ(one.Text(), Get("Board", "QuadRendererComponent", R"(,"path":"color.g")").Text());
        // A string is always a path, whatever it spells
        EXPECT_EQ(Call("scene_tree", Format(R"({{"node":"{}"}})", id)).ErrorCode(), "node_not_found");
    }

    TEST_F(SceneControlTest, AnIdKeepsNamingItsNodeWhileItsPathChanges) {
        SceneNode& node = Node("Two");
        const uint64_t id = node.GetRuntimeId();
        const auto expectPath = [&](StringView path) {
            const ControlReply reply = CallById("scene_get", id, R"(,"component":"TransformComponent","path":"x")");
            EXPECT_EQ(StringOf(reply.Result(), "node"), path) << reply.ErrorMessage().c_str();
            EXPECT_EQ(MemberOf(reply.Result(), "id").AsUint64(), id);
            EXPECT_EQ(NumberOf(reply.Result(), "value"), 5.0);
        };

        const IntrusivePtr<SceneNode> namesake = _scene->CreateNode("Two"_intern);
        ASSERT_TRUE(_scene->MoveNode(*namesake, nullptr, 0));
        expectPath("Two[1]");
        _scene->GetRootNode().RemoveChild(namesake.Get());
        expectPath("Two");
        node.SetName("Renamed/Two"_intern);
        expectPath(R"(Renamed\/Two)");
    }

    TEST_F(SceneControlTest, TheIdOfARemovedNodeIsNotFoundAndGoesToNoOtherNode) {
        const IntrusivePtr<SceneNode> cell(&Node("Board/Cell[1]"));
        const IntrusivePtr<SceneNode> gem(&Node("Board/Cell[1]/Gem"));
        SceneNode& board = Node("Board");

        board.RemoveChild(cell.Get());
        const IntrusivePtr<SceneNode> again = _scene->CreateNode("Cell"_intern, &board);

        ASSERT_EQ(&Node("Board/Cell[1]"), again.Get());
        EXPECT_NE(again->GetRuntimeId(), cell->GetRuntimeId());
        for (const uint64_t id : {cell->GetRuntimeId(), gem->GetRuntimeId()}) {
            EXPECT_EQ(CallById("scene_tree", id).ErrorCode(), "node_not_found") << id;
            EXPECT_EQ(CallById("scene_get", id, R"(,"component":"TransformComponent")").ErrorCode(), "node_not_found") << id;
        }
    }

    TEST_F(SceneControlTest, TheIdOfTheRootOrOfANodeOfAnotherSceneIsNotFound) {
        const IntrusivePtr<SceneManager> other = _manager;
        const uint64_t elsewhere = Node("Board").GetRuntimeId();
        ASSERT_NO_FATAL_FAILURE(Load(kNodes));

        EXPECT_EQ(CallById("scene_tree", elsewhere).ErrorCode(), "node_not_found");
        EXPECT_EQ(CallById("scene_tree", _scene->GetRootNode().GetRuntimeId()).ErrorCode(), "node_not_found");
    }

    TEST_F(SceneControlTest, AStructIsReadWholeAsItsMathMembersOrAsTheTextSceneSetTakes) {
        Load(R"(<node name="Thing"><components>
  <component type="TransformComponent"/>
  <component type="QuadRendererComponent"><color r="10" g="20" b="30" a="255"/></component>
  <component type="BoxColliderComponent"><size x="8" y="4"/></component>
  <component type="Polygon2DColliderComponent"><points><item x="1" y="2"/><item x="10" y="0"/><item x="0" y="10"/></points></component>
</components></node>)");
        struct Read {
            StringView component;
            StringView path;
            StringView value;
        };
        for (const Read& read : {Read{"TransformComponent", "rotation", R"({"x":0.0,"y":0.0,"z":0.0,"w":1.0})"}, Read{"BoxColliderComponent", "size", R"({"x":8.0,"y":4.0,"z":0.0})"},
                                 Read{"Polygon2DColliderComponent", "points[1]", R"({"x":10.0,"y":0.0})"}, Read{"QuadRendererComponent", "color", R"("10,20,30,255")"}}) {
            const ControlReply reply = Get("Thing", read.component, Format(R"(,"path":"{}")", read.path));

            ASSERT_TRUE(reply.IsOk()) << String(read.path).c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_EQ(RawOf(reply.Result(), "value"), read.value) << String(read.path).c_str();
        }
        EXPECT_EQ(Get("Thing", "Polygon2DColliderComponent", R"(,"path":"points")").ErrorCode(), "not_a_value") << "a list is no value";
    }

    TEST_F(SceneControlTest, TheIndexPicksAmongTheComponentsOfOneType) {
        EXPECT_EQ(NumberOf(Get("Two", "TransformComponent", R"(,"path":"x")").Result(), "value"), 5.0);
        EXPECT_EQ(NumberOf(Get("Two", "TransformComponent", R"(,"index":1,"path":"x")").Result(), "value"), 6.0);
        EXPECT_EQ(Get("Two", "TransformComponent", R"(,"index":2)").ErrorCode(), "component_not_found");
    }

    TEST_F(SceneControlTest, ARequestThatNamesNothingIsRefusedWithItsCode) {
        EXPECT_EQ(Get("Nowhere", "TransformComponent").ErrorCode(), "node_not_found");
        EXPECT_EQ(Get("Board/Cell[2]", "TransformComponent").ErrorCode(), "node_not_found");
        EXPECT_EQ(Call("scene_tree", R"({"node":"Nowhere"})").ErrorCode(), "node_not_found");
        EXPECT_EQ(Get("Board", "SpriteRendererComponent").ErrorCode(), "component_not_found");
        EXPECT_EQ(Get("Board", "TransformComponent", R"(,"path":"depth")").ErrorCode(), "not_found");
        EXPECT_EQ(Get("Board", "TransformComponent", R"(,"path":"x..y")").ErrorCode(), "invalid_path");
    }

    TEST_F(SceneControlTest, ParamsOfTheWrongShapeAreInvalid) {
        const String longPath(SceneNodePathLimits::kMaxPathBytes + 1, 'a');
        String deepPath = "a";
        for (size_t i = 0; i < SceneNodePathLimits::kMaxSegments; ++i) {
            deepPath += "/a";
        }
        for (const StringView node : {StringView(R"(Board\)"), StringView(R"(Board\x)"), StringView("Board[99999999999]"), StringView(longPath), StringView(deepPath)}) {
            EXPECT_EQ(Get(node, "TransformComponent").ErrorCode(), "invalid_params") << String(node).c_str();
        }
        EXPECT_EQ(Call("scene_get", R"({"component":"TransformComponent"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("scene_get", R"({"node":"Board"})").ErrorCode(), "invalid_params");
        // Neither a string nor an integer of 1 or more that fits int64
        for (const StringView node : {"0", "-1", "1.5", "true", "null", "[1]", "9223372036854775808"}) {
            EXPECT_EQ(Call("scene_get", Format(R"({{"node":{},"component":"TransformComponent"}})", node)).ErrorCode(), "invalid_params") << String(node).c_str();
            // Optional here: a `null` is a member left out
            if (node != "null") {
                EXPECT_EQ(Call("scene_tree", Format(R"({{"node":{}}})", node)).ErrorCode(), "invalid_params") << String(node).c_str();
            }
        }
        EXPECT_EQ(Get("Board", "TransformComponent", R"(,"index":-1)").ErrorCode(), "invalid_params");
        EXPECT_EQ(Get("Board", "TransformComponent", R"(,"path":3)").ErrorCode(), "invalid_params");
        for (const StringView params : {StringView(R"({"limit":0})"), StringView(R"({"limit":1.5})")}) {
            EXPECT_EQ(Call("scene_tree", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(Call("scene_tree", Format("{{\"limit\":{}}}", SceneControlLimits::kMaxTreeNodes + 1)).ErrorCode(), "invalid_params");
    }

    TEST_F(SceneControlTest, WithNoActiveSceneTheMethodsSaySo) {
        _active = nullptr;

        EXPECT_EQ(Call("scene_tree").ErrorCode(), "no_scene");
        EXPECT_EQ(Get("Board", "TransformComponent").ErrorCode(), "no_scene");
    }

    TEST_F(SceneControlTest, NoTextOfARequestIsInterned) {
        const String node = FreshText("sceneNode");
        const String component = FreshText("sceneComponent");
        const String field = FreshText("sceneField");

        EXPECT_EQ(Call("scene_tree", Format("{{\"node\":\"{}\"}}", node)).ErrorCode(), "node_not_found");
        EXPECT_EQ(Get(node, component).ErrorCode(), "node_not_found");
        EXPECT_EQ(Get("Board", component).ErrorCode(), "component_not_found");
        EXPECT_EQ(Get("Board", "TransformComponent", Format(",\"path\":\"{}\"", field)).ErrorCode(), "not_found");

        for (const String& text : {node, component, field}) {
            EXPECT_FALSE(PoolString::Find(StringView(text)).has_value()) << text.c_str();
        }
    }

    namespace {

        constexpr const char* kAudioMount = "test_scene_control";
        constexpr StringView kClip = "test_scene_control/stereo-tone.ogg";

        // Fields of every kind, a component that keeps a loaded texture, one that keeps a loaded clip and a canvas
        constexpr StringView kWritableNodes = R"(
<node name="Thing"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="3" height="4"/>
  <component type="QuadRendererComponent"><color r="10" g="20" b="30" a="255"/></component>
  <component type="TextComponent" text="before"/>
  <component type="ParticleEmitterComponent"/>
  <component type="ClickableComponent" actionName="SceneControlKnown"/>
  <component type="SpriteRendererComponent"/>
  <component type="AudioSourceComponent" clip="test_scene_control/stereo-tone.ogg" volume="0.5"/>
  <component type="UICanvasComponent"><elements><element type="UIPanel" name="Plate" width="30"><children><element type="UIElement" name="Label"/></children></element></elements></component>
</components></node>)";

        class NodeEdits : public SubscriptionHolder {
        public:
            NodeEdits() {
                Subscribe<SceneEvents::SceneNodeEditedEvent, &NodeEdits::OnEdited>(this);
            }

            Vector<Pair<const Scene*, const SceneNode*>> edits;

        private:
            void OnEdited(const SceneEvents::SceneNodeEditedEvent& event) {
                edits.push_back({event.scene, event.node});
            }
        };

        class SceneControlSetTest : public SceneControlTest {
        protected:
            void SetUp() override {
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kAudioMount), AudioFixtureFolder()));
                CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
                Load(kWritableNodes);
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetResourceManager().ClearCache();
                CoreManager::GetFileSystem().Unmount(PoolString::Intern(kAudioMount));
            }

            /// `scene_set` of `Thing`; @p value is a JSON value
            ControlReply Set(StringView component, StringView path, StringView value, const IntrusivePtr<ControlClient>& client = {}) {
                const String params = Format(R"({{"node":"Thing","component":"{}","path":"{}","value":{}}})", component, path, value);
                ControlReply reply;
                _service.Post(MakeRequestText(1, "scene_set", params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
                _service.Drain();
                return reply;
            }

            /// The text of the `value` that `scene_get` reads
            String Read(StringView component, StringView path) {
                return RawOf(Get("Thing", component, Format(",\"path\":\"{}\"", path)).Result(), "value");
            }

            template <typename T>
            T& Component() {
                return Require(Node("Thing").GetComponent<T>());
            }

            /// Registers the methods again, in the authoring mode while _authoring is true
            void RegisterWithAuthoring() {
                RegisterSceneControl(_service, [this] { return _active; }, [this] { return _authoring; }, &_history);
            }

            bool _authoring = false;
        };

    }  // namespace

    TEST_F(SceneControlSetTest, EachKindOfValueIsWrittenAndAnsweredAsTheFieldHoldsIt) {
        struct Write {
            StringView component;
            StringView path;
            StringView value;
            StringView held;
        };
        for (const Write& write : {Write{"ParticleEmitterComponent", "playOnStart", "false", "false"}, Write{"ParticleEmitterComponent", "effect.burstCount", "-3", "-3"},
                                   Write{"ParticleEmitterComponent", "effect.seed", "4000000000", "4000000000"}, Write{"TransformComponent", "x", "-1.5", "-1.5"},
                                   Write{"QuadRendererComponent", "color.r", "200", "200"}, Write{"TextComponent", "text", R"("a text nothing has seen")", R"("a text nothing has seen")"},
                                   Write{"QuadRendererComponent", "blend", R"("Add")", R"("Add")"}, Write{"QuadRendererComponent", "blend", "2", R"("Multiply")"}}) {
            const ControlReply reply = Set(write.component, write.path, write.value);

            ASSERT_TRUE(reply.IsOk()) << String(write.path).c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_EQ(RawOf(reply.Result(), "value"), write.held) << String(write.path).c_str();
            EXPECT_EQ(Read(write.component, write.path), write.held) << String(write.path).c_str();
        }
    }

    TEST_F(SceneControlSetTest, ASavedElementAttributeIsReadByItsPathAndWrittenByEitherName) {
        EXPECT_TRUE(Contains(Get("Thing", "UICanvasComponent").Text(), R"("width":"30")"));
        const ControlReply flat = Get("Thing", "UICanvasComponent", R"(,"path":"elements[0].width")");
        EXPECT_EQ(flat.ErrorCode(), "not_found");
        EXPECT_TRUE(Contains(flat.ErrorMessage(), "'elements[0].style.width' (members: value, unit)")) << flat.ErrorMessage().c_str();

        const ControlReply written = Set("UICanvasComponent", "elements[0].width.value", "50");

        ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(written.Result(), "path"), R"("elements[0].style.width.value")");
        EXPECT_TRUE(Contains(Get("Thing", "UICanvasComponent").Text(), R"("width":"50")"));
        // What no element has in its style or box is refused as it was asked
        const ControlReply unknown = Set("UICanvasComponent", "elements[0].colour", "1");
        EXPECT_EQ(unknown.ErrorCode(), "not_found");
        EXPECT_TRUE(Contains(unknown.ErrorMessage(), "'elements[0]' has no member 'colour'")) << unknown.ErrorMessage().c_str();
    }

    TEST_F(SceneControlSetTest, AWholeValueIsTakenInTheTextOfAFileOrAsANumberAndAnsweredAsText) {
        struct Write {
            StringView component;
            StringView path;
            StringView value;
            StringView resolved;
            StringView held;
        };
        for (const Write& write : {Write{"UICanvasComponent", "elements[0].width", R"("90%")", "elements[0].style.width", R"("90%")"},
                                   Write{"UICanvasComponent", "elements[0].style.width", "240", "elements[0].style.width", R"("240")"},
                                   Write{"UICanvasComponent", "elements[0].x", R"("-12px")", "elements[0].style.x", R"("-12")"},
                                   Write{"UICanvasComponent", "elements[0].children[0].height", R"("50%")", "elements[0].children[0].style.height", R"("50%")"},
                                   Write{"UICanvasComponent", "elements[0].anchor", R"("Center")", "elements[0].style.anchor", R"("Center")"},
                                   Write{"UICanvasComponent", "elements[0].fontSize", "30", "elements[0].style.fontSize", "30.0"},
                                   Write{"UICanvasComponent", "elements[0].color", R"("#FFD68C")", "elements[0].color", R"("255,214,140,255")"},
                                   Write{"UICanvasComponent", "elements[0].borderColor", R"("1,2,3,4")", "elements[0].box.borderColor", R"("1,2,3,4")"},
                                   Write{"UICanvasComponent", "elements[0].cornerRadius", "6", "elements[0].box.cornerRadius", R"("6")"},
                                   Write{"UICanvasComponent", "elements[0].box.cornerRadius", R"("8,8,0,0")", "elements[0].box.cornerRadius", R"("8,8,0,0")"},
                                   Write{"UICanvasComponent", "elements[0].cornerRadius.topLeft", "2", "elements[0].box.cornerRadius.topLeft", "2.0"},
                                   Write{"QuadRendererComponent", "color", R"("#00FF0080")", "color", R"("0,255,0,128")"}}) {
            const ControlReply reply = Set(write.component, write.path, write.value);

            ASSERT_TRUE(reply.IsOk()) << String(write.path).c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_EQ(RawOf(reply.Result(), "path"), Format("\"{}\"", write.resolved)) << String(write.path).c_str();
            EXPECT_EQ(RawOf(reply.Result(), "value"), write.held) << String(write.path).c_str();
        }
    }

    TEST_F(SceneControlSetTest, AWholeValueIsOneStepThatOneUndoTakesBack) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");

        ASSERT_TRUE(Set("UICanvasComponent", "elements[0].width", R"("90%")", client).IsOk());
        ASSERT_TRUE(Set("QuadRendererComponent", "color", R"("1,2,3,4")", client).IsOk());

        ASSERT_EQ(_history.GetSteps().GetStepCount(), 2u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Set elements of UICanvasComponent");
        EXPECT_EQ(_service.Touches().Size(), 2u);

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Read("QuadRendererComponent", "color.r"), "10");
        EXPECT_EQ(Read("QuadRendererComponent", "color.a"), "255");
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Read("UICanvasComponent", "elements[0].style.width.value"), "30.0");
        EXPECT_EQ(Read("UICanvasComponent", "elements[0].style.width.unit"), R"("Pixels")");
        EXPECT_FALSE(_history.IsDirty());

        // The value held already, written whole, is no step either
        ASSERT_TRUE(Set("UICanvasComponent", "elements[0].width", "30").IsOk());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlSetTest, AWholeValueThatCannotBeTakenChangesNothingAndSaysTheSpelling) {
        struct Refusal {
            StringView path;
            StringView value;
            StringView code;
            StringView says;
        };
        for (const Refusal& refusal : {Refusal{"elements[0].width", R"("wide")", "type_mismatch", "\"90%\""}, Refusal{"elements[0].width", "true", "type_mismatch", "\"90%\""},
                                       Refusal{"elements[0].width", R"("nan%")", "out_of_range", "finite"}, Refusal{"elements[0].color", R"("red")", "type_mismatch", "#RRGGBB"},
                                       Refusal{"elements[0].color", "1", "type_mismatch", "#RRGGBB"}, Refusal{"elements[0].color", R"("@primary")", "type_mismatch", "scene_put"},
                                       Refusal{"elements[0].cornerRadius", R"("8,8")", "type_mismatch", "topLeft,topRight,bottomRight,bottomLeft"}}) {
            const ControlReply reply = Set("UICanvasComponent", refusal.path, refusal.value);

            EXPECT_EQ(reply.ErrorCode(), refusal.code) << String(refusal.path).c_str();
            EXPECT_TRUE(Contains(reply.ErrorMessage(), refusal.says)) << reply.ErrorMessage().c_str();
        }

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlSetTest, AVectorIsTakenWholeAsATextAndStillReadByItsMembers) {
        Load(R"(<node name="Thing"><components>
  <component type="BoxColliderComponent"><size x="8" y="4"/></component>
  <component type="VectorProbeComponent"/>
</components></node>)");

        const ControlReply reply = Set("BoxColliderComponent", "size", R"("1.5, 2, -3")");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(reply.Result(), "value"), R"("1.5,2,-3")");
        EXPECT_EQ(Read("BoxColliderComponent", "size"), R"({"x":1.5,"y":2.0,"z":-3.0})");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        // Doubles keep what a float would round
        EXPECT_EQ(RawOf(Set("VectorProbeComponent", "wide", R"("0.1,16777217,0")").Result(), "value"), R"("0.1,16777217,0")");
        for (const StringView bad : {R"("1,2")", R"("1,2,3,4")", R"("1,up,3")", "5"}) {
            const ControlReply refused = Set("BoxColliderComponent", "size", bad);

            EXPECT_EQ(refused.ErrorCode(), "type_mismatch") << String(bad).c_str();
            EXPECT_TRUE(Contains(refused.ErrorMessage(), "a text \"x,y,z\"; a member, such as size.x")) << refused.ErrorMessage().c_str();
        }
        // The range refuses the second member, after the first went in
        EXPECT_EQ(Set("VectorProbeComponent", "bounded", R"("1,99,1")").ErrorCode(), "out_of_range");
        EXPECT_EQ(Read("VectorProbeComponent", "bounded"), R"({"x":0.0,"y":0.0,"z":0.0})");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

    TEST_F(SceneControlSetTest, ARefusedWriteChangesNothingAndReportsNothing) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");
        const NodeEdits edits;

        EXPECT_EQ(Set("AudioSourceComponent", "volume", "2", client).ErrorCode(), "out_of_range");
        EXPECT_EQ(Set("TransformComponent", "x", R"("wide")", client).ErrorCode(), "type_mismatch");
        EXPECT_EQ(Set("QuadRendererComponent", "color.r", "300", client).ErrorCode(), "out_of_range");
        EXPECT_EQ(Set("ParticleEmitterComponent", "effect", "1", client).ErrorCode(), "not_a_value");
        const ControlReply turn = Set("TransformComponent", "rotation", "true", client);
        EXPECT_EQ(turn.ErrorCode(), "type_mismatch");
        EXPECT_TRUE(Contains(turn.ErrorMessage(), "a turn takes degrees")) << turn.ErrorMessage().c_str();
        EXPECT_EQ(Set("QuadRendererComponent", "colour", "1", client).ErrorCode(), "not_found");
        EXPECT_EQ(Set("TransformComponent", "x", "[1]", client).ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("scene_set", R"({"node":"Thing","component":"TransformComponent","value":1})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x"})").ErrorCode(), "invalid_params");

        EXPECT_EQ(Read("AudioSourceComponent", "volume"), "0.5");
        EXPECT_EQ(Read("TransformComponent", "x"), "1.0");
        EXPECT_EQ(Read("QuadRendererComponent", "color.r"), "10");
        EXPECT_EQ(_service.Touches().Size(), 0u);
        EXPECT_TRUE(edits.edits.empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlSetTest, ANameFieldTakesOnlyATextThePoolHolds) {
        const String unknown = FreshText("sceneAction");

        const ControlReply refused = Set("ClickableComponent", "actionName", Format("\"{}\"", unknown));

        EXPECT_EQ(refused.ErrorCode(), "interning");
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());
        EXPECT_EQ(Read("ClickableComponent", "actionName"), R"("SceneControlKnown")");

        const PoolString known = PoolString::Intern(StringView(unknown));
        EXPECT_TRUE(Set("ClickableComponent", "actionName", Format("\"{}\"", unknown)).IsOk());
        EXPECT_EQ(Component<ClickableComponent>()._actionName, known);
        EXPECT_TRUE(Set("ClickableComponent", "actionName", R"("")").IsOk());
        EXPECT_TRUE(Component<ClickableComponent>()._actionName.Empty());
    }

    TEST_F(SceneControlSetTest, ANewNameGoesInOnlyWhileTheProgramIsAuthoredAsAskedByEachRequest) {
        RegisterWithAuthoring();
        const String authored = FreshText("sceneAuthored");
        const String authoredValue = Format("\"{}\"", authored);

        EXPECT_EQ(Set("ClickableComponent", "actionName", authoredValue).ErrorCode(), "interning");
        EXPECT_FALSE(PoolString::Find(StringView(authored)).has_value());

        _authoring = true;
        const ControlReply written = Set("ClickableComponent", "actionName", authoredValue);
        ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
        EXPECT_EQ(Read("ClickableComponent", "actionName"), authoredValue);

        _authoring = false;
        const String late = FreshText("sceneLate");
        EXPECT_EQ(Set("ClickableComponent", "actionName", Format("\"{}\"", late)).ErrorCode(), "interning");
        EXPECT_FALSE(PoolString::Find(StringView(late)).has_value());
    }

    TEST_F(SceneControlSetTest, AnAuthoredNameIsNoLongerThanTheReadersTake) {
        RegisterWithAuthoring();
        _authoring = true;
        String longest = FreshText("sceneLongName");
        longest.resize(ReaderLimits::kMaxPoolStringBytes, 'a');
        const String tooLong = longest + 'a';

        EXPECT_EQ(Set("ClickableComponent", "actionName", Format("\"{}\"", tooLong)).ErrorCode(), "interning");
        EXPECT_FALSE(PoolString::Find(StringView(tooLong)).has_value());
        EXPECT_TRUE(Set("ClickableComponent", "actionName", Format("\"{}\"", longest)).IsOk());
    }

    TEST_F(SceneControlSetTest, ANewNameHoldsNoControlCharacter) {
        RegisterWithAuthoring();
        _authoring = true;
        const String stem = FreshText("sceneControlName");

        for (const char control : {'\0', '\n'}) {
            const String name = stem + control + 'x';
            const String value = Format("\"{}{}x\"", stem, control == '\0' ? "\\u0000" : "\\n");

            // A NUL is refused of every text field, before the question whether a name may be new
            EXPECT_EQ(Set("ClickableComponent", "actionName", value).ErrorCode(), control == '\0' ? "out_of_range" : "interning") << value.c_str();

            EXPECT_FALSE(PoolString::Find(StringView(name)).has_value());
            EXPECT_EQ(Read("ClickableComponent", "actionName"), R"("SceneControlKnown")");
        }
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneControlSetTest, AComponentThatCannotBeDisabledIsNotSwitchedOff) {
        const ControlReply reply = Set("TransformComponent", "enabled", "false");

        EXPECT_EQ(reply.ErrorCode(), "read_only");
        EXPECT_NE(reply.ErrorMessage().find("enabled"), String::npos) << reply.ErrorMessage().c_str();
        EXPECT_TRUE(Component<TransformComponent>().IsEnabled());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(Set("TransformComponent", "enabled", "true").IsOk());
    }

    TEST_F(SceneControlSetTest, AWriteTheFieldRefusesInternsNothingWhileAuthoring) {
        RegisterWithAuthoring();
        _authoring = true;
        Node("Thing").AddComponent(New<EnabledProbeComponent>());
        const String name = FreshText("sceneUnwritable");
        const String value = Format("\"{}\"", name);

        EXPECT_EQ(Set("EnabledProbeComponent", "fixedName", value).ErrorCode(), "read_only");
        EXPECT_EQ(Set("EnabledProbeComponent", "secretName", value).ErrorCode(), "hidden");

        EXPECT_FALSE(PoolString::Find(StringView(name)).has_value());
    }

    TEST_F(SceneControlSetTest, ASpriteReloadsItsTextureForTheFieldsThatNameItOnly) {
        auto& sprite = Component<SpriteRendererComponent>();
        constexpr uint8_t kPixels[2 * 2 * 4] = {};
        sprite.SetTexture(CoreManager::GetRenderer()->CreateTexture(kPixels, 2, 2));
        const ITexture* const own = sprite.GetTexture().Get();
        ASSERT_NE(own, nullptr);

        ASSERT_TRUE(Set("SpriteRendererComponent", "flipX", "true").IsOk());
        EXPECT_EQ(sprite.GetTexture().Get(), own);

        // No path and no sprite: the reload leaves the component with no texture
        ASSERT_TRUE(Set("SpriteRendererComponent", "texturePath", R"("")").IsOk());
        EXPECT_EQ(sprite.GetTexture().Get(), nullptr);
    }

    TEST_F(SceneControlSetTest, AnAudioSourceLoadsTheClipThatWasWritten) {
        const auto& source = Component<AudioSourceComponent>();
        ASSERT_NE(source.GetLoadedClip(), nullptr);

        ASSERT_TRUE(Set("AudioSourceComponent", "clip", R"("")").IsOk());
        EXPECT_EQ(source.GetLoadedClip(), nullptr);

        ASSERT_TRUE(Set("AudioSourceComponent", "clip", Format("\"{}\"", kClip)).IsOk());
        ASSERT_NE(source.GetLoadedClip(), nullptr);
        EXPECT_EQ(source.GetLoadedClip()->GetState(), ResourceState::Loaded);
    }

    TEST_F(SceneControlSetTest, AWriteIntoTheElementsOfACanvasMakesItLayOutAgain) {
        UICanvasLayout& layout = Component<UICanvasComponent>().GetLayout();
        UILayoutContext context;
        context.outputWidth = 800.0f;
        context.outputHeight = 600.0f;
        layout.Update(context);
        ASSERT_TRUE(layout.IsValid());

        ASSERT_TRUE(Set("UICanvasComponent", "elements[0].blocksInput", "true").IsOk());

        EXPECT_FALSE(layout.IsValid());
    }

    TEST_F(SceneControlSetTest, TheEnabledFlagIsWrittenThroughSetEnabledAndReportedAsAnyWrite) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");
        const NodeEdits edits;
        const IntrusivePtr<EnabledProbeComponent> probe = New<EnabledProbeComponent>();
        Node("Thing").AddComponent(probe);
        EXPECT_EQ(Read("EnabledProbeComponent", "enabled"), "true");

        const ControlReply reply = Set("EnabledProbeComponent", "enabled", "false", client);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(reply.Result(), "value"), "false");
        EXPECT_EQ(Read("EnabledProbeComponent", "enabled"), "false");
        EXPECT_EQ(probe->enabledChanges, 1);
        EXPECT_EQ(probe->written, (Vector<String>{"enabled"}));
        ASSERT_EQ(_service.Touches().Size(), 1u);
        EXPECT_EQ(_service.Touches().At(0).field, "enabled");
        EXPECT_TRUE(edits.edits.empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        EXPECT_EQ(Set("EnabledProbeComponent", "enabled", "0", client).ErrorCode(), "type_mismatch");
        EXPECT_FALSE(probe->IsEnabled());
    }

    TEST_F(SceneControlSetTest, AWriteByIdTouchesAndEditsThatNode) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");
        const NodeEdits edits;
        const SceneNode& node = Node("Thing");
        const uint64_t id = node.GetRuntimeId();

        ControlReply reply;
        _service.Post(
            MakeRequestText(1, "scene_set", Format(R"({{"node":{},"component":"QuadRendererComponent","path":"color.g","value":5}})", id)),
            [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
        _service.Drain();

        EXPECT_EQ(reply.Text(), Format(R"({{"id":1,"ok":true,"result":{{"component":"QuadRendererComponent","id":{},"node":"Thing","path":"color.g","value":5}}}})", id));
        ASSERT_EQ(_service.Touches().Size(), 1u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, id);
        EXPECT_TRUE(edits.edits.empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
    }

    TEST_F(SceneControlSetTest, AWriteIsATouchOfTheTopFieldAndAStepOfTheHistory) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");
        const NodeEdits edits;
        const SceneNode& node = Node("Thing");

        ASSERT_TRUE(Set("QuadRendererComponent", "color.g", "5", client).IsOk());

        ASSERT_EQ(_service.Touches().Size(), 1u);
        const ControlTouch& touch = _service.Touches().At(0);
        EXPECT_EQ(touch.nodeId, node.GetRuntimeId());
        EXPECT_EQ(touch.component, "QuadRendererComponent");
        EXPECT_EQ(touch.field, "color");
        EXPECT_EQ(touch.client.Get(), client.Get());
        ASSERT_EQ(_service.Activity().Size(), 1u);
        EXPECT_EQ(_service.Activity().At(0).node, node.GetRuntimeId());
        EXPECT_TRUE(edits.edits.empty());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Set color of QuadRendererComponent");
    }

    TEST_F(SceneControlSetTest, AWriteIsAStepThatAnUndoAndARedoTakeBackAndForth) {
        ASSERT_TRUE(Set("TransformComponent", "x", "-1.5").IsOk());
        ASSERT_TRUE(Set("QuadRendererComponent", "color.g", "5").IsOk());
        ASSERT_TRUE(Set("ClickableComponent", "actionName", R"("")").IsOk());
        ASSERT_TRUE(Set("TextComponent", "text", R"("a text nothing has seen")").IsOk());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 4u);
        EXPECT_EQ(_history.GetSteps().GetLabel(1), "Set color of QuadRendererComponent");
        EXPECT_TRUE(_history.IsDirty());

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Read("TextComponent", "text"), R"("before")");
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Read("ClickableComponent", "actionName"), R"("SceneControlKnown")");
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Read("QuadRendererComponent", "color.g"), "20");
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Read("TransformComponent", "x"), "1.0");
        EXPECT_FALSE(_history.IsDirty());

        ASSERT_EQ(_history.JumpTo(*_scene, 4), EditResult::Applied);
        EXPECT_EQ(Read("TransformComponent", "x"), "-1.5");
        EXPECT_EQ(Read("QuadRendererComponent", "color.g"), "5");
        EXPECT_EQ(Read("TextComponent", "text"), R"("a text nothing has seen")");
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneControlSetTest, TheEnabledFlagIsAStepToo) {
        const IntrusivePtr<EnabledProbeComponent> probe = New<EnabledProbeComponent>();
        Node("Thing").AddComponent(probe);

        ASSERT_TRUE(Set("EnabledProbeComponent", "enabled", "false").IsOk());
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Set enabled of EnabledProbeComponent");

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(probe->IsEnabled());
        EXPECT_EQ(Read("EnabledProbeComponent", "enabled"), "true");
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlSetTest, TheValueHeldAlreadyIsNoStep) {
        ASSERT_TRUE(Set("TransformComponent", "x", "1").IsOk());
        ASSERT_TRUE(Set("QuadRendererComponent", "color.r", "10").IsOk());

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlSetTest, ANodeThatIsGeneratedOrBelowOneIsWrittenWithNoStepAndNoMark) {
        SceneNode& thing = Node("Thing");
        thing.AddChild("Made"_intern);
        SceneNode& made = Node("Thing/Made");
        ASSERT_TRUE(made.IsGenerated());
        made.AddComponent(New<EnabledProbeComponent>());
        const NodeEdits edits;

        const ControlReply reply = Call("scene_set", R"({"node":"Thing/Made","component":"EnabledProbeComponent","path":"enabled","value":false})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        ASSERT_EQ(edits.edits.size(), 1u);
        EXPECT_EQ(edits.edits[0].second, &made);
    }

    TEST_F(SceneControlTest, ANullNodeOfTheTreeIsOneLeftOut) {
        const ControlReply reply = Call("scene_tree", R"({"node":null})");

        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
    }

}  // namespace BECore::Tests
