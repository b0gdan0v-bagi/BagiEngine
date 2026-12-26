// The control methods that give a node a component, take one away and reorder those of a type: `scene_add_component`, `scene_remove_component` and
// `scene_move_component`.

#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // `Two` holds a type twice, which only a file can say
        constexpr StringView kComponentNodes = R"(
<node name="Thing"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="3" height="4"/>
  <component type="QuadRendererComponent"><color r="10" g="20" b="30" a="255"/></component>
</components></node>
<node name="Two"><components>
  <component type="TransformComponent" x="5"/>
  <component type="TransformComponent" x="6"/>
</components></node>
<node name="Actor"><components>
  <component type="ScriptComponent" script="a.luau"/>
  <component type="TransformComponent"/>
  <component type="ScriptComponent" script="b.luau"/>
  <component type="ScriptComponent" script="c.luau"/>
</components></node>)";

        /// A component of another test of this executable that asserts a canvas beside it
        constexpr StringView kNeedsACanvas = "UIDerivedScreen";

        class StructureEvents : public SubscriptionHolder {
        public:
            StructureEvents() {
                Subscribe<SceneEvents::SceneStructureEditedEvent, &StructureEvents::OnEdited>(this);
            }

            Vector<const Scene*> scenes;

        private:
            void OnEdited(const SceneEvents::SceneStructureEditedEvent& event) {
                scenes.push_back(event.scene);
            }
        };

        class SceneControlComponentsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(kComponentNodes);
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                RegisterSceneControl(_service, [this] { return _active; }, {}, &_history);
                RegisterSceneComponentsControl(_service, [this] { return _active; }, _history);
                _client = _service.OpenLocalClient("tool");
            }

            ControlReply Call(StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
                _service.Drain();
                return reply;
            }

            SceneNode& Node(StringView path) {
                const auto found = FindSceneNodeByPath(_scene->GetRootNode(), path);
                return Require(found.has_value() ? *found : nullptr);
            }

            /// The answer `{component, id, node}` of a successful call
            static void ExpectComponent(const ControlReply& reply, StringView component, uint64_t id, StringView path) {
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_EQ(RawOf(reply.View(), "result"), Format(R"({{"component":"{}","id":{},"node":"{}"}})", component, id, path));
            }

            /// The answer `{component, id, index, node}` of a successful add or move
            static void ExpectPlace(const ControlReply& reply, StringView component, uint64_t id, uint32_t index, StringView path) {
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_EQ(RawOf(reply.View(), "result"), Format(R"({{"component":"{}","id":{},"index":{},"node":"{}"}})", component, id, index, path));
            }

            /// The components of the node as objects
            Vector<const IComponent*> Objects(StringView path) {
                Vector<const IComponent*> objects;
                for (const auto& component : Node(path).GetComponents()) {
                    objects.push_back(component.Get());
                }
                return objects;
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;  // what the provider gives
            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _client;
        };

    }  // namespace

    TEST_F(SceneControlComponentsTest, AnAddAndARemovalAreStepsThatBringTheFieldsAndThePlaceBack) {
        SceneNode& node = Node("Thing");
        const uint64_t id = node.GetRuntimeId();
        const Vector<String> loaded = ComponentTexts(node);

        ExpectPlace(Call("scene_add_component", R"({"node":"Thing","type":"TextComponent"})"), "TextComponent", id, 0, "Thing");
        const Vector<String> added = ComponentTexts(node);
        ASSERT_EQ(added.size(), 4u);
        EXPECT_TRUE(_history.IsDirty());
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(ComponentTexts(node), loaded);
        EXPECT_FALSE(_history.IsDirty());
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(ComponentTexts(node), added);

        // The first of four: it comes back in front, with the fields the file gave it
        ExpectComponent(Call("scene_remove_component", Format(R"({{"node":{},"component":"TransformComponent"}})", id)), "TransformComponent", id, "Thing");
        EXPECT_EQ(ComponentTexts(node), (Vector<String>{added[1], added[2], added[3]}));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(ComponentTexts(node), added);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

    TEST_F(SceneControlComponentsTest, AChangeIsAnnouncedAndReportedAsATouchOfTheComponent) {
        const StructureEvents events;
        const uint64_t id = Node("Thing").GetRuntimeId();

        ASSERT_TRUE(Call("scene_add_component", R"({"node":"Thing","type":"TextComponent"})").IsOk());
        ASSERT_TRUE(Call("scene_remove_component", R"({"node":"Thing","component":"QuadRendererComponent","index":0})").IsOk());

        EXPECT_EQ(events.scenes, (Vector<const Scene*>{_scene, _scene}));
        ASSERT_EQ(_service.Touches().Size(), 2u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, id);
        EXPECT_EQ(_service.Touches().At(0).component, "TextComponent");
        EXPECT_EQ(_service.Touches().At(1).component, "QuadRendererComponent");
        EXPECT_TRUE(_service.Touches().At(1).field.empty());
    }

    TEST_F(SceneControlComponentsTest, TheTouchOfAScriptNamesWhichOneOfTheNodeItWas) {
        ASSERT_TRUE(Call("scene_move_component", R"({"node":"Actor","component":"ScriptComponent","index":2,"to":1})").IsOk());
        ASSERT_TRUE(Call("scene_set", R"({"node":"Actor","component":"ScriptComponent","index":2,"path":"script","value":"d.luau"})").IsOk());

        ASSERT_EQ(_service.Touches().Size(), 2u);
        EXPECT_EQ(_service.Touches().At(0).index, 1u);
        EXPECT_EQ(_service.Touches().At(1).index, 2u);
    }

    TEST_F(SceneControlComponentsTest, ARefusedCallChangesNothingAndInternsNothing) {
        SceneNode& spawned = Require(_scene->CreateNode("Spawned"_intern, &Node("Thing")));
        spawned.AddComponent(AbstractFactory<IComponent>::GetInstance().Create(StringView("TransformComponent")));
        const String fresh = FreshText("sceneComponentType");
        const StructureEvents events;
        const Vector<String> thing = ComponentTexts(Node("Thing"));
        const Vector<String> two = ComponentTexts(Node("Two"));
        const uint64_t root = _scene->GetRootNode().GetRuntimeId();

        struct Refusal {
            StringView method;
            String params;
            StringView code;
        };
        const Vector<Refusal> refusals{
            {"scene_add_component", R"({"type":"TextComponent"})", "invalid_params"},
            {"scene_add_component", R"({"node":"Thing"})", "invalid_params"},
            {"scene_add_component", R"({"node":"Thing","type":7})", "invalid_params"},
            {"scene_add_component", R"({"node":"Nowhere","type":"TextComponent"})", "node_not_found"},
            {"scene_add_component", Format(R"({{"node":{},"type":"TextComponent"}})", root), "node_not_found"},
            {"scene_add_component", R"({"node":"Thing/Spawned","type":"TextComponent"})", "generated_node"},
            {"scene_add_component", Format(R"({{"node":"Thing","type":"{}"}})", fresh), "unknown_type"},
            // A type of the registry that is no component
            {"scene_add_component", R"({"node":"Thing","type":"SceneNode"})", "unknown_type"},
            {"scene_add_component", R"({"node":"Thing","type":"QuadRendererComponent"})", "component_exists"},
            {"scene_remove_component", R"({"component":"TransformComponent"})", "invalid_params"},
            {"scene_remove_component", R"({"node":"Thing"})", "invalid_params"},
            {"scene_remove_component", R"({"node":"Thing","component":"TransformComponent","index":-1})", "invalid_params"},
            {"scene_remove_component", R"({"node":"Two","component":"TransformComponent","index":1})", "invalid_params"},
            {"scene_remove_component", R"({"node":"Two","component":"TransformComponent","index":2})", "component_not_found"},
            {"scene_remove_component", Format(R"({{"node":"Thing","component":"{}"}})", fresh), "component_not_found"},
            {"scene_remove_component", R"({"node":"Nowhere","component":"TransformComponent"})", "node_not_found"},
            {"scene_remove_component", R"({"node":"Thing/Spawned","component":"TransformComponent"})", "generated_node"},
            {"scene_move_component", R"({"node":"Actor","component":"ScriptComponent"})", "invalid_params"},
            {"scene_move_component", R"({"node":"Actor","component":"ScriptComponent","to":3})", "invalid_params"},
            {"scene_move_component", R"({"node":"Actor","component":"ScriptComponent","to":-1})", "invalid_params"},
            {"scene_move_component", R"({"node":"Actor","component":"ScriptComponent","index":3,"to":0})", "component_not_found"},
            {"scene_move_component", R"({"node":"Two","component":"TransformComponent","index":1,"to":0})", "invalid_params"},
            {"scene_move_component", R"({"node":"Two","component":"TransformComponent","to":1})", "invalid_params"},
            {"scene_move_component", R"({"node":"Thing/Spawned","component":"TransformComponent","to":0})", "generated_node"},
            {"scene_move_component", R"({"node":"Nowhere","component":"TransformComponent","to":0})", "node_not_found"},
        };
        for (const Refusal& refusal : refusals) {
            EXPECT_EQ(Call(refusal.method, refusal.params).ErrorCode(), refusal.code) << String(refusal.method).c_str() << " " << refusal.params.c_str();
        }
        _active = nullptr;
        EXPECT_EQ(Call("scene_add_component", R"({"node":"Thing","type":"TextComponent"})").ErrorCode(), "no_scene");
        EXPECT_EQ(Call("scene_remove_component", R"({"node":"Thing","component":"TransformComponent"})").ErrorCode(), "no_scene");

        EXPECT_EQ(ComponentTexts(Node("Thing")), thing);
        EXPECT_EQ(ComponentTexts(Node("Two")), two);
        EXPECT_EQ(spawned.GetComponents().size(), 1u);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_service.Touches().Size(), 0u);
        EXPECT_TRUE(events.scenes.empty());
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

    TEST_F(SceneControlComponentsTest, AScriptIsAddedBesideTheOthersAndAnyOfThemIsRemoved) {
        const uint64_t id = Node("Actor").GetRuntimeId();
        const Vector<String> loaded = ComponentTexts(Node("Actor"));

        ExpectPlace(Call("scene_add_component", R"({"node":"Actor","type":"ScriptComponent"})"), "ScriptComponent", id, 3, "Actor");
        ASSERT_EQ(ComponentTexts(Node("Actor")).size(), 5u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);

        ExpectComponent(Call("scene_remove_component", R"({"node":"Actor","component":"ScriptComponent","index":1})"), "ScriptComponent", id, "Actor");
        EXPECT_EQ(ComponentTexts(Node("Actor")), (Vector<String>{loaded[0], loaded[1], loaded[3]}));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(ComponentTexts(Node("Actor")), loaded);
    }

    TEST_F(SceneControlComponentsTest, AMoveIsOneStepThatGivesAComponentItsPlaceAmongThoseOfItsType) {
        const StructureEvents events;
        const uint64_t id = Node("Actor").GetRuntimeId();
        const Vector<const IComponent*> loaded = Objects("Actor");

        ExpectPlace(Call("scene_move_component", R"({"node":"Actor","component":"ScriptComponent","to":2})"), "ScriptComponent", id, 2, "Actor");
        // The transform between the scripts is no part of the count
        EXPECT_EQ(Objects("Actor"), (Vector<const IComponent*>{loaded[1], loaded[2], loaded[3], loaded[0]}));
        EXPECT_EQ(events.scenes.size(), 1u);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Objects("Actor"), loaded);

        ExpectPlace(Call("scene_move_component", R"({"node":"Actor","component":"ScriptComponent","index":2,"to":0})"), "ScriptComponent", id, 0, "Actor");
        EXPECT_EQ(Objects("Actor"), (Vector<const IComponent*>{loaded[3], loaded[0], loaded[1], loaded[2]}));
    }

    TEST_F(SceneControlComponentsTest, AMoveToTheSamePlaceRecordsNoStepButIsATouch) {
        const StructureEvents events;
        const uint64_t id = Node("Actor").GetRuntimeId();

        ExpectPlace(Call("scene_move_component", R"({"node":"Actor","component":"ScriptComponent","index":1,"to":1})"), "ScriptComponent", id, 1, "Actor");
        ExpectPlace(Call("scene_move_component", R"({"node":"Thing","component":"TransformComponent","to":0})"), "TransformComponent", Node("Thing").GetRuntimeId(), 0, "Thing");

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(events.scenes.empty());
        EXPECT_EQ(_service.Touches().Size(), 2u);
    }

    TEST_F(SceneControlComponentsTest, EveryCreatableTypeGoesOnABareNodeAndComesOffAgain) {
        for (const ClassMeta& meta : AbstractFactory<IComponent>::GetInstance().GetRegisteredTypes()) {
            if (meta.typeName == kNeedsACanvas) {
                continue;
            }
            SCOPED_TRACE(String(meta.typeName).c_str());
            SceneNode& node = Require(_scene->CreateNode("Bare"_intern));
            node.SetGenerated(false);
            const uint64_t id = node.GetRuntimeId();

            const ControlReply added = Call("scene_add_component", Format(R"({{"node":{},"type":"{}"}})", id, meta.typeName));
            ASSERT_TRUE(added.IsOk()) << added.ErrorMessage().c_str();
            EXPECT_TRUE(node.GetComponent(meta.typeName));
            const ControlReply removed = Call("scene_remove_component", Format(R"({{"node":{},"component":"{}"}})", id, meta.typeName));
            ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
            EXPECT_TRUE(node.GetComponents().empty());
        }
    }

}  // namespace BECore::Tests
